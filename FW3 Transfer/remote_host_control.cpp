#include "remote_host_control.hpp"
#include "remote_service_protocol.hpp"

#include "remote_driver.hpp"
#include "remote_input.hpp"
#include "remote_session.hpp"
#include "transfer.hpp"

#include <algorithm>
#include <objbase.h>
#include <sddl.h>
#include <set>
#include <thread>
#include <utility>
#include <vector>

namespace fw3::transfer::remote {
namespace {

constexpr std::wstring_view prefix = hostEventPrefix;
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

std::wstring host_approval_path() {
    const auto user = process_user(GetCurrentProcess());
    LPWSTR sid{};
    if (user.empty() || !ConvertSidToStringSidW(reinterpret_cast<const TOKEN_USER*>(user.data())->User.Sid, &sid)) return {};
    const auto path = std::wstring(hostApprovalKey) + sid;
    LocalFree(sid);
    return path;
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

HANDLE request_managed_host(std::wstring_view event, const std::set<std::string>& allowed) {
    HostRequest request;
    if (event.size() >= request.event.size() || allowed.empty() || allowed.size() > request.peers.size()) return nullptr;
    std::ranges::copy(event, request.event.begin());
    for (const auto& peer : allowed) {
        if (!valid_device_id(peer) || !managed_host_peer_approved(peer)) return nullptr;
        std::ranges::copy(peer, request.peers[request.count++].begin());
    }
    const auto manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!manager) return nullptr;
    const auto service = OpenServiceW(manager, serviceName, SERVICE_QUERY_STATUS);
    SERVICE_STATUS_PROCESS status{};
    DWORD needed{};
    const bool running = service && QueryServiceStatusEx(service, SC_STATUS_PROCESS_INFO,
        reinterpret_cast<BYTE*>(&status), sizeof(status), &needed) && status.dwCurrentState == SERVICE_RUNNING;
    if (service) CloseServiceHandle(service);
    CloseServiceHandle(manager);
    if (!running) return nullptr;
    const auto connection = CreateFileW(servicePipe, FILE_READ_DATA | FILE_WRITE_DATA | SYNCHRONIZE, 0, nullptr,
        OPEN_EXISTING, FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    if (connection == INVALID_HANDLE_VALUE) return nullptr;
    const auto pipe = owned(connection);
    ULONG server{};
    if (!GetNamedPipeServerProcessId(pipe.get(), &server) || server != status.dwProcessId) return nullptr;
    const auto completion = owned(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!completion) return nullptr;
    const auto exchange = [&](bool write, void* data, DWORD size) {
        OVERLAPPED io{};
        io.hEvent = completion.get();
        ResetEvent(io.hEvent);
        DWORD transferred{};
        const bool complete = write ? WriteFile(pipe.get(), data, size, &transferred, &io)
                                    : ReadFile(pipe.get(), data, size, &transferred, &io);
        if (complete) return transferred == size;
        if (GetLastError() != ERROR_IO_PENDING) return false;
        if (WaitForSingleObject(io.hEvent, 2500) == WAIT_OBJECT_0)
            return GetOverlappedResult(pipe.get(), &io, &transferred, FALSE) && transferred == size;
        CancelIoEx(pipe.get(), &io);
        GetOverlappedResult(pipe.get(), &io, &transferred, TRUE);
        return false;
    };
    DWORD pid{};
    if (!exchange(true, &request, sizeof(request)) || !exchange(false, &pid, sizeof(pid))) return nullptr;
    const auto process = pid ? OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr;
    BYTE acknowledge = process ? 1 : 0;
    if (!exchange(true, &acknowledge, sizeof(acknowledge))) {
        if (process) CloseHandle(process);
        return nullptr;
    }
    return process;
}

bool managed_host_peer_approved(std::string_view peer) {
    const auto path = host_approval_path();
    if (path.empty()) return false;
    DWORD approved{}, size = sizeof(approved);
    return RegGetValueW(HKEY_LOCAL_MACHINE, path.c_str(), wide(peer).c_str(), RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY,
                        nullptr, &approved, &size) == ERROR_SUCCESS && approved == 1;
}

bool set_managed_host_peer(std::string_view peer, bool approve) {
    if (!process_is_elevated() || !valid_device_id(peer)) return false;
    const auto path = host_approval_path();
    if (path.empty()) return false;
    HKEY key{};
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY,
                       nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
    const auto name = wide(peer);
    const DWORD enabled = 1;
    const auto status = approve ? RegSetValueExW(key, name.c_str(), 0, REG_DWORD,
                               reinterpret_cast<const BYTE*>(&enabled), sizeof(enabled))
                               : RegDeleteValueW(key, name.c_str());
    RegCloseKey(key);
    return status == ERROR_SUCCESS || (!approve && status == ERROR_FILE_NOT_FOUND);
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
    const auto listenerDone = owned(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    const auto sessionDone = owned(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!listenerDone || !sessionDone) return 1;
    std::jthread lifetime([&](std::stop_token done) {
        std::stop_callback wake(done, [&] { SetEvent(listenerDone.get()); });
        const HANDLE signals[]{listenerDone.get(), owner.get(), events[Event::stop]};
        if (WaitForMultipleObjects(3, signals, FALSE, INFINITE) != WAIT_OBJECT_0) host.request_stop();
    });
    const Network network;
    HostCallbacks callbacks;
    callbacks.ready = [&] { SetEvent(events[Event::ready]); };
    callbacks.allowed = [&](std::string_view key) { return allowed.contains(key) && managed_host_peer_approved(key); };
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
        ResetEvent(sessionDone.get());
        SetEvent(events[Event::active]);
        SetEvent(events[Event::changed]);
        std::jthread endSession([&](std::stop_token done) {
            std::stop_callback wake(done, [&] { SetEvent(sessionDone.get()); });
            const HANDLE signals[]{sessionDone.get(), events[Event::disconnect]};
            if (WaitForMultipleObjects(2, signals, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) channel.stop();
        });
        host_session(channel, mode, events.name);
        endSession.request_stop();
        ResetEvent(events[Event::active]);
        SetEvent(events[Event::changed]);
    };
    listen(data_folder(), host.get_token(), callbacks);
    ResetEvent(events[Event::ready]);
    return 0;
}

} // namespace fw3::transfer::remote
