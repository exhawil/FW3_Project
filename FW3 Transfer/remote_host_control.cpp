#include "remote_host_control.hpp"

#include "remote_driver.hpp"
#include "remote_input.hpp"
#include "remote_session.hpp"
#include "transfer.hpp"

#include <algorithm>
#include <objbase.h>
#include <set>
#include <thread>
#include <utility>
#include <vector>

namespace fw3::transfer::remote {
namespace {

constexpr std::wstring_view prefix = L"Local\\FW3TransferManagedHost-";
constexpr std::array suffixes{L"-stop", L"-disconnect", L"-active", L"-changed", L"-driver", L"-ready"};

std::shared_ptr<void> owned(HANDLE handle) {
    return {handle, [](void* value) { if (value) CloseHandle(value); }};
}

std::vector<BYTE> process_user(HANDLE process) {
    HANDLE token{};
    if (!OpenProcessToken(process, TOKEN_QUERY, &token)) return {};
    const auto close = owned(token);
    DWORD size{};
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    if (!size) return {};
    std::vector<BYTE> user(size);
    if (!GetTokenInformation(token, TokenUser, user.data(), size, &size)) return {};
    return user;
}

} // namespace

HostControl HostControl::create() {
    GUID id{};
    wchar_t text[39]{};
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, text, 39)) return {};
    HostControl result;
    result.name = std::wstring(prefix) + text;
    for (unsigned i = 0; i < count; ++i) {
        const auto eventName = result.name + suffixes[i];
        const auto handle = CreateEventW(nullptr, i == stop || i == active || i == ready, FALSE, eventName.c_str());
        const auto error = GetLastError();
        result.events[i] = owned(handle);
        if (!handle || error == ERROR_ALREADY_EXISTS) return {};
    }
    return result;
}

HostControl HostControl::open(std::wstring name) {
    GUID id{};
    if (!name.starts_with(prefix) || name.size() != prefix.size() + 38 ||
        FAILED(CLSIDFromString(name.c_str() + prefix.size(), &id))) return {};
    HostControl result;
    result.name = std::move(name);
    for (unsigned i = 0; i < count; ++i) {
        const auto eventName = result.name + suffixes[i];
        result.events[i] = owned(OpenEventW(SYNCHRONIZE | EVENT_MODIFY_STATE, FALSE, eventName.c_str()));
    }
    return result;
}

HostControl::operator bool() const {
    return std::ranges::all_of(events, [](const auto& event) { return static_cast<bool>(event); });
}

int run_managed_host(DWORD parent, std::wstring name, std::span<wchar_t* const> permitted) {
    using Event = HostControl;
    if (!process_is_elevated()) return 1;
    const auto owner = owned(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, parent));
    const auto events = HostControl::open(std::move(name));
    DWORD ownerSession{}, hostSession{};
    if (!owner || !events ||
        !ProcessIdToSessionId(parent, &ownerSession) ||
        !ProcessIdToSessionId(GetCurrentProcessId(), &hostSession) || ownerSession != hostSession)
        return 1;
    const auto parentUser = process_user(owner.get());
    const auto workerUser = process_user(GetCurrentProcess());
    if (parentUser.empty() || workerUser.empty() ||
        !EqualSid(reinterpret_cast<const TOKEN_USER*>(parentUser.data())->User.Sid,
                  reinterpret_cast<const TOKEN_USER*>(workerUser.data())->User.Sid)) return 1;
    std::set<std::string, std::less<>> allowed;
    for (const auto* key : permitted) {
        const auto id = utf8(key);
        if (!valid_device_id(id)) return 1;
        allowed.insert(id);
    }
    if (allowed.empty()) return 1;

    std::stop_source host;
    const HANDLE shutdown[]{owner.get(), events[Event::stop]};
    std::jthread lifetime([&](std::stop_token done) {
        while (!done.stop_requested()) {
            if (WaitForMultipleObjects(2, shutdown, FALSE, 150) == WAIT_TIMEOUT) continue;
            host.request_stop();
            return;
        }
    });
    const Network network;
    HostCallbacks callbacks;
    callbacks.ready = [&] { SetEvent(events[Event::ready]); };
    callbacks.allowed = [&](std::string_view key) { return allowed.contains(key); };
    callbacks.session = [&](Channel& channel, Mode mode, std::string_view) {
        bool missing{};
        try { missing = driver_status() == L"absent"; } catch (...) {}
        if (missing) {
            SetEvent(events[Event::driverMissing]);
            if (mode.view == View::extended) {
                const auto notice = utf8(missingDriverNotice);
                channel.send(Message::status, notice);
                return;
            }
        }
        ResetEvent(events[Event::disconnect]);
        SetEvent(events[Event::active]);
        SetEvent(events[Event::changed]);
        std::jthread endSession([&](std::stop_token done) {
            while (!done.stop_requested()) {
                if (WaitForSingleObject(events[Event::disconnect], 150) == WAIT_TIMEOUT) continue;
                channel.stop();
                return;
            }
        });
        host_session(channel, mode);
        endSession.request_stop();
        ResetEvent(events[Event::active]);
        SetEvent(events[Event::changed]);
    };
    listen(data_folder(), host.get_token(), callbacks);
    ResetEvent(events[Event::ready]);
    return 0;
}

} // namespace fw3::transfer::remote
