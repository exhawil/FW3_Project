#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "remote_service_protocol.hpp"

#include <sddl.h>
#include <userenv.h>
#include <objbase.h>
#include <algorithm>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {
using namespace fw3::transfer::remote;

struct HandleClose { void operator()(void* value) const noexcept { CloseHandle(value); } };
using Handle = std::unique_ptr<void, HandleClose>;
struct ServiceState {
    SERVICE_STATUS_HANDLE status{};
    Handle stop;
};

void report(ServiceState& state, DWORD status, DWORD error = NO_ERROR) {
    SERVICE_STATUS value{SERVICE_WIN32_OWN_PROCESS, status,
        status == SERVICE_RUNNING ? static_cast<DWORD>(SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN) : 0UL,
        error, 0, 0, 0};
    SetServiceStatus(state.status, &value);
}

DWORD WINAPI control(DWORD state, DWORD, void*, void* context) {
    if (state != SERVICE_CONTROL_STOP && state != SERVICE_CONTROL_SHUTDOWN) return ERROR_CALL_NOT_IMPLEMENTED;
    auto& service = *static_cast<ServiceState*>(context);
    SetEvent(service.stop.get());
    return NO_ERROR;
}

std::wstring image_path(HANDLE process) {
    std::wstring path(32768, L'\0');
    DWORD size = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(process, 0, path.data(), &size)) return {};
    path.resize(size);
    return path;
}

template <typename T>
bool token_value(HANDLE token, TOKEN_INFORMATION_CLASS kind, T& value) {
    DWORD length{};
    return GetTokenInformation(token, kind, &value, sizeof(value), &length) != FALSE;
}

std::vector<BYTE> token_user(HANDLE token) {
    DWORD length{};
    GetTokenInformation(token, TokenUser, nullptr, 0, &length);
    std::vector<BYTE> bytes(length);
    if (bytes.empty() || !GetTokenInformation(token, TokenUser, bytes.data(), length, &length)) return {};
    return bytes;
}

Handle create_host(HANDLE pipe, const std::wstring& expected, const HostRequest& request, DWORD& processId) {
    const auto end = std::find(request.event.begin(), request.event.end(), L'\0');
    const std::wstring_view event(request.event.data(), static_cast<size_t>(end - request.event.begin()));
    GUID unique{};
    if (end == request.event.end() || !event.starts_with(hostEventPrefix) ||
        event.size() != std::wstring_view(hostEventPrefix).size() + 38 ||
        FAILED(CLSIDFromString(event.data() + std::wstring_view(hostEventPrefix).size(), &unique)) ||
        request.version != 1 || !request.count || request.count > request.peers.size()) return {};
    for (size_t i = 0; i < request.count; ++i) {
        const auto& peer = request.peers[i];
        if (std::ranges::any_of(peer, [](char ch) { return !((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f')); }) ||
            std::ranges::all_of(peer, [](char ch) { return ch == '0'; })) return {};
    }
    ULONG pid{}, session{};
    if (!GetNamedPipeClientProcessId(pipe, &pid) || !GetNamedPipeClientSessionId(pipe, &session) || !session) return {};
    const Handle parent(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid));
    if (!parent || _wcsicmp(image_path(parent.get()).c_str(), expected.c_str()) != 0 ||
        WaitForSingleObject(parent.get(), 0) != WAIT_TIMEOUT) return {};
    HANDLE source{};
    if (!OpenProcessToken(parent.get(), TOKEN_QUERY, &source)) return {};
    const Handle token(source);
    TOKEN_ELEVATION_TYPE type{};
    DWORD tokenSession{};
    if (!token_value(token.get(), TokenElevationType, type) || type != TokenElevationTypeLimited ||
        !token_value(token.get(), TokenSessionId, tokenSession) || tokenSession != session) return {};
    TOKEN_LINKED_TOKEN linked{};
    if (!token_value(token.get(), TokenLinkedToken, linked) || !linked.LinkedToken) return {};
    const Handle admin(linked.LinkedToken);
    const auto sourceUser = token_user(token.get());
    const auto adminUser = token_user(admin.get());
    TOKEN_ELEVATION adminElevation{};
    if (sourceUser.empty() || adminUser.empty() ||
        !EqualSid(reinterpret_cast<const TOKEN_USER*>(sourceUser.data())->User.Sid,
                  reinterpret_cast<const TOKEN_USER*>(adminUser.data())->User.Sid) ||
        !token_value(admin.get(), TokenElevation, adminElevation) || !adminElevation.TokenIsElevated ||
        !token_value(admin.get(), TokenSessionId, tokenSession) || tokenSession != session) return {};
    LPWSTR sid{};
    if (!ConvertSidToStringSidW(reinterpret_cast<const TOKEN_USER*>(sourceUser.data())->User.Sid, &sid)) return {};
    const auto approvals = std::wstring(hostApprovalKey) + sid;
    LocalFree(sid);
    for (size_t i = 0; i < request.count; ++i) {
        const auto& peer = request.peers[i];
        const std::wstring name(peer.begin(), peer.end());
        DWORD approved{}, size = sizeof(approved);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, approvals.c_str(), name.c_str(), RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY,
                        nullptr, &approved, &size) != ERROR_SUCCESS || approved != 1) return {};
    }
    HANDLE primary{};
    if (!DuplicateTokenEx(admin.get(), TOKEN_QUERY | TOKEN_DUPLICATE | TOKEN_ASSIGN_PRIMARY, nullptr,
                          SecurityImpersonation, TokenPrimary, &primary)) return {};
    const Handle launchToken(primary);
    // All command-line fields are generated here or validated as a GUID or lowercase hexadecimal.
    std::wstring command = L"\"" + expected + L"\" --remote-host-managed " + std::to_wstring(pid) +
                           L" \"" + std::wstring(event) + L"\"";
    for (size_t i = 0; i < request.count; ++i) {
        command += L' ';
        command.append(request.peers[i].begin(), request.peers[i].end());
    }
    void* environment{};
    if (!CreateEnvironmentBlock(&environment, launchToken.get(), FALSE)) return {};
    wchar_t desktop[] = L"winsta0\\default";
    STARTUPINFOW startup{sizeof(startup)};
    startup.lpDesktop = desktop;
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION info{};
    const auto directory = std::filesystem::path(expected).parent_path();
    const auto started = CreateProcessAsUserW(launchToken.get(), expected.c_str(), command.data(), nullptr, nullptr,
        FALSE, CREATE_UNICODE_ENVIRONMENT, environment, directory.c_str(), &startup, &info);
    DestroyEnvironmentBlock(environment);
    if (!started) return {};
    CloseHandle(info.hThread);
    processId = info.dwProcessId;
    return Handle(info.hProcess);
}

bool finish_io(HANDLE pipe, HANDLE stop, OVERLAPPED& io, DWORD& transferred, DWORD timeout) {
    if (GetLastError() != ERROR_IO_PENDING) return false;
    HANDLE events[]{stop, io.hEvent};
    if (WaitForMultipleObjects(2, events, FALSE, timeout) == WAIT_OBJECT_0 + 1)
        return GetOverlappedResult(pipe, &io, &transferred, FALSE) != FALSE;
    CancelIoEx(pipe, &io);
    GetOverlappedResult(pipe, &io, &transferred, TRUE);
    return false;
}

void WINAPI service_main(DWORD, wchar_t**) {
    ServiceState state;
    state.stop.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!state.stop) return;
    state.status = RegisterServiceCtrlHandlerExW(serviceName, control, &state);
    if (!state.status) return;
    const auto expected = (std::filesystem::path(image_path(GetCurrentProcess())).parent_path() / L"FW3Transfer.exe").wstring();
    PSECURITY_DESCRIPTOR security{};
    // Interactive callers can request the fixed helper, but they cannot create additional pipe instances.
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:P(A;;GA;;;SY)(A;;0x12019b;;;IU)S:(ML;;NW;;;ME)", SDDL_REVISION_1, &security, nullptr)) {
        report(state, SERVICE_STOPPED, GetLastError());
        return;
    }
    SECURITY_ATTRIBUTES access{sizeof(access), security, FALSE};
    Handle pipe(CreateNamedPipeW(servicePipe, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_REJECT_REMOTE_CLIENTS, 1, sizeof(DWORD), sizeof(HostRequest), 0, &access));
    LocalFree(security);
    if (pipe.get() == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        pipe.release();
        report(state, SERVICE_STOPPED, error);
        return;
    }
    Handle completion(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!completion) {
        report(state, SERVICE_STOPPED, GetLastError());
        return;
    }
    report(state, SERVICE_RUNNING);
    while (WaitForSingleObject(state.stop.get(), 0) == WAIT_TIMEOUT) {
        OVERLAPPED io{};
        io.hEvent = completion.get();
        ResetEvent(io.hEvent);
        DWORD bytes{};
        if (!ConnectNamedPipe(pipe.get(), &io)) {
            const auto error = GetLastError();
            if (error == ERROR_NO_DATA) { DisconnectNamedPipe(pipe.get()); continue; }
            if (error != ERROR_PIPE_CONNECTED && !finish_io(pipe.get(), state.stop.get(), io, bytes, INFINITE)) break;
        }
        ResetEvent(io.hEvent);
        HostRequest request{};
        DWORD pid{};
        Handle process;
        if ((ReadFile(pipe.get(), &request, sizeof(request), &bytes, &io) ||
             finish_io(pipe.get(), state.stop.get(), io, bytes, 3000)) && bytes == sizeof(request)) {
            try { process = create_host(pipe.get(), expected, request, pid); } catch (...) {}
        }
        ResetEvent(io.hEvent);
        const bool replied = WriteFile(pipe.get(), &pid, sizeof(pid), &bytes, &io) ||
                             finish_io(pipe.get(), state.stop.get(), io, bytes, 3000);
        if (replied) {
            BYTE acknowledge{};
            ResetEvent(io.hEvent);
            const bool received = ReadFile(pipe.get(), &acknowledge, sizeof(acknowledge), &bytes, &io) ||
                                  finish_io(pipe.get(), state.stop.get(), io, bytes, 3000);
            if ((!received || bytes != sizeof(acknowledge) || acknowledge != 1) && process)
                TerminateProcess(process.get(), 1);
        } else if (process) TerminateProcess(process.get(), 1);
        DisconnectNamedPipe(pipe.get());
    }
    report(state, SERVICE_STOPPED);
}
} // namespace

int wmain() {
    SERVICE_TABLE_ENTRYW entries[]{{const_cast<wchar_t*>(serviceName), service_main}, {nullptr, nullptr}};
    return StartServiceCtrlDispatcherW(entries) ? 0 : static_cast<int>(GetLastError());
}
