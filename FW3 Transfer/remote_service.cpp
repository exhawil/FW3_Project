#include "remote_secure_protocol.hpp"

#include <sddl.h>
#include <userenv.h>
#include <objbase.h>
#include <wtsapi32.h>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {
using namespace fw3::transfer::remote;

struct HandleClose { void operator()(void* value) const noexcept { CloseHandle(value); } };
using Handle = std::unique_ptr<void, HandleClose>;
using LocalMemory = std::unique_ptr<void, decltype(&LocalFree)>;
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

std::wstring sid_string(const std::vector<BYTE>& user) {
    LPWSTR text{};
    if (user.empty() || !ConvertSidToStringSidW(reinterpret_cast<const TOKEN_USER*>(user.data())->User.Sid, &text))
        return {};
    const LocalMemory owned(text, LocalFree);
    return text;
}

bool managed_event_name(std::wstring_view event) {
    constexpr std::wstring_view prefix = hostEventPrefix;
    GUID unique{};
    return event.starts_with(prefix) && event.size() == prefix.size() + 38 &&
           SUCCEEDED(CLSIDFromString(event.data() + prefix.size(), &unique));
}

void consent_start_failure(PCWSTR step, DWORD error) noexcept {
    const auto log = RegisterEventSourceW(nullptr, serviceName);
    if (!log) return;
    wchar_t message[128]{};
    swprintf_s(message, L"UAC remote control: %s (Windows error %lu)", step, error);
    PCWSTR strings[]{message};
    ReportEventW(log, EVENTLOG_WARNING_TYPE, 0, 1, nullptr, 1, 0, strings, nullptr);
    DeregisterEventSource(log);
}

Handle system_session_token(DWORD session) {
    HANDLE source{};
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_ADJUST_PRIVILEGES | TOKEN_DUPLICATE, &source)) return {};
    const Handle token(source);
    HANDLE primary{};
    if (!DuplicateTokenEx(source, TOKEN_QUERY | TOKEN_DUPLICATE | TOKEN_ASSIGN_PRIMARY |
                                  TOKEN_ADJUST_DEFAULT | TOKEN_ADJUST_SESSIONID,
                          nullptr, SecurityImpersonation, TokenPrimary, &primary))
        return {};
    Handle launchToken(primary);
    struct LaunchPrivileges {
        DWORD PrivilegeCount{};
        LUID_AND_ATTRIBUTES Privileges[2]{};
    } requested{2}, previous{};
    DWORD returned{};
    if (!LookupPrivilegeValueW(nullptr, SE_TCB_NAME, &requested.Privileges[0].Luid) ||
        !LookupPrivilegeValueW(nullptr, SE_ASSIGNPRIMARYTOKEN_NAME, &requested.Privileges[1].Luid))
        return {};
    for (auto& entry : requested.Privileges) entry.Attributes = SE_PRIVILEGE_ENABLED;
    if (!AdjustTokenPrivileges(source, FALSE, reinterpret_cast<TOKEN_PRIVILEGES*>(&requested),
                               sizeof(previous), reinterpret_cast<TOKEN_PRIVILEGES*>(&previous), &returned))
        return {};
    auto error = GetLastError();
    if (error == ERROR_SUCCESS && !SetTokenInformation(primary, TokenSessionId, &session, sizeof(session)))
        error = GetLastError();
    if (previous.PrivilegeCount)
        AdjustTokenPrivileges(source, FALSE, reinterpret_cast<TOKEN_PRIVILEGES*>(&previous), 0, nullptr, nullptr);
    if (error != ERROR_SUCCESS) return {};
    return launchToken;
}

DWORD wait_for_consent_worker(HANDLE stop, HANDLE worker, HANDLE ready) {
    const HANDLE signals[]{stop, worker, ready};
    switch (WaitForMultipleObjects(static_cast<DWORD>(std::size(signals)), signals, FALSE, 3000)) {
    case WAIT_OBJECT_0: return ERROR_CANCELLED;
    case WAIT_OBJECT_0 + 1: {
        DWORD status{};
        if (!GetExitCodeProcess(worker, &status)) return GetLastError();
        return status ? status : ERROR_PROCESS_ABORTED;
    }
    case WAIT_OBJECT_0 + 2: return ERROR_SUCCESS;
    case WAIT_TIMEOUT: return ERROR_TIMEOUT;
    default: return GetLastError();
    }
}

bool start_consent_worker(DWORD hostPid, std::wstring_view event, HANDLE stop) {
    const auto failed = [](PCWSTR step, DWORD error) {
        consent_start_failure(step, error);
        return false;
    };
    DWORD session{};
    if (!ProcessIdToSessionId(hostPid, &session)) return failed(L"Find host session", GetLastError());
    if (!session) return failed(L"Find host session", ERROR_INVALID_PARAMETER);
    const auto launchToken = system_session_token(session);
    if (!launchToken) return failed(L"Create session token", GetLastError());

    const auto readyName = consent_ready_name(event);
    PSECURITY_DESCRIPTOR security{};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"O:SYD:P(A;;GA;;;SY)", SDDL_REVISION_1,
                                                               &security, nullptr))
        return failed(L"Create readiness security descriptor", GetLastError());
    SECURITY_ATTRIBUTES access{sizeof(access), security, FALSE};
    SetLastError(ERROR_SUCCESS);
    const Handle ready(CreateEventW(&access, TRUE, FALSE, readyName.c_str()));
    const auto readyError = GetLastError();
    LocalFree(security);
    if (!ready || readyError == ERROR_ALREADY_EXISTS) return failed(L"Create readiness event", readyError);

    const auto serviceImage = std::filesystem::path(image_path(GetCurrentProcess()));
    if (serviceImage.empty()) return failed(L"QueryFullProcessImageName", GetLastError());
    const auto directory = serviceImage.parent_path();
    const auto image = directory / consentExecutable;
    std::wstring command = L"\"" + image.wstring() + L"\" --consent-worker " + std::to_wstring(hostPid) + L" " +
                           std::to_wstring(GetCurrentProcessId()) + L" \"" + std::wstring(event) + L"\"";
    wchar_t desktop[] = L"winsta0\\default";
    STARTUPINFOW startup{sizeof(startup)};
    startup.lpDesktop = desktop;
    PROCESS_INFORMATION info{};
    if (!CreateProcessAsUserW(launchToken.get(), image.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                              nullptr, directory.c_str(), &startup, &info))
        return failed(L"CreateProcessAsUser", GetLastError());
    CloseHandle(info.hThread);
    const Handle worker(info.hProcess);
    const auto status = wait_for_consent_worker(stop, worker.get(), ready.get());
    if (status == ERROR_SUCCESS) return true;
    if (WaitForSingleObject(worker.get(), 0) == WAIT_TIMEOUT) TerminateProcess(worker.get(), status);
    return status == ERROR_CANCELLED ? false : failed(L"UAC helper initialization", status);
}

template<class T> bool query_session(DWORD session, WTS_INFO_CLASS property, T& value) {
    LPWSTR data{};
    DWORD bytes{};
    const bool valid = WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, session, property, &data, &bytes) &&
                       data && bytes >= sizeof(value);
    if (valid) std::memcpy(&value, data, sizeof(value));
    if (data) WTSFreeMemory(data);
    return valid;
}

Handle create_gamepad_worker(HANDLE pipe, const std::filesystem::path& cli, const GamepadRequest& request, DWORD& workerPid) {
    GUID tag{};
    if (request.version != 1 || request.tag[0] != L'{' || request.tag[37] != L'}' || request.tag[38] != L'\0' ||
        FAILED(CLSIDFromString(request.tag.data(), &tag))) return {};
    ULONG pid{}, session{};
    if (!GetNamedPipeClientProcessId(pipe, &pid) || !GetNamedPipeClientSessionId(pipe, &session) || !session ||
        session == WTSGetActiveConsoleSessionId()) return {};
    USHORT protocol{};
    WTS_CONNECTSTATE_CLASS state{};
    if (!query_session(session, WTSClientProtocolType, protocol) || protocol != 2 ||
        !query_session(session, WTSConnectState, state) || state != WTSActive) return {};
    const Handle parent(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid));
    if (!parent || WaitForSingleObject(parent.get(), 0) != WAIT_TIMEOUT ||
        _wcsicmp(image_path(parent.get()).c_str(), cli.c_str()) != 0) return {};
    HANDLE source{};
    if (!OpenProcessToken(parent.get(), TOKEN_QUERY, &source)) return {};
    const Handle token(source);
    TOKEN_ELEVATION elevation{};
    DWORD tokenSession{};
    if (!token_value(token.get(), TokenElevation, elevation) || elevation.TokenIsElevated ||
        !token_value(token.get(), TokenSessionId, tokenSession) || tokenSession != session) return {};
    const auto sid = sid_string(token_user(token.get()));
    if (sid.empty()) return {};
    DWORD approved{}, bytes = sizeof(approved);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, gamepadApprovalKey, sid.c_str(), RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY,
                    nullptr, &approved, &bytes) != ERROR_SUCCESS || approved != 1) return {};

    const auto launchToken = system_session_token(session);
    if (!launchToken) return {};
    PSECURITY_DESCRIPTOR security{};
    const auto descriptor = L"D:P(A;;GA;;;SY)(A;;0x101000;;;" + sid + L")";
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(descriptor.c_str(), SDDL_REVISION_1, &security, nullptr))
        return {};
    const LocalMemory ownedSecurity(security, LocalFree);
    SECURITY_ATTRIBUTES access{sizeof(access), ownedSecurity.get(), FALSE};
    std::wstring command = L"\"" + cli.native() + L"\" --gamepad-worker " + std::to_wstring(pid) + L" " + request.tag.data();
    wchar_t desktop[] = L"winsta0\\default";
    STARTUPINFOW startup{sizeof(startup)};
    startup.lpDesktop = desktop;
    PROCESS_INFORMATION info{};
    const bool launched = session != WTSGetActiveConsoleSessionId() &&
        CreateProcessAsUserW(launchToken.get(), cli.c_str(), command.data(), &access, nullptr, FALSE, CREATE_NO_WINDOW,
                             nullptr, cli.parent_path().c_str(), &startup, &info);
    if (!launched) return {};
    CloseHandle(info.hThread);
    workerPid = info.dwProcessId;
    return Handle(info.hProcess);
}

Handle create_host(HANDLE pipe, const std::wstring& expected, const HostRequest& request, DWORD& processId) {
    const auto end = std::find(request.event.begin(), request.event.end(), L'\0');
    const std::wstring_view event(request.event.data(), static_cast<size_t>(end - request.event.begin()));
    if (end == request.event.end() || !managed_event_name(event) ||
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
    const auto sid = sid_string(sourceUser);
    if (sid.empty()) return {};
    const auto approvals = std::wstring(hostApprovalKey) + sid;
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
    const std::unique_ptr<void, decltype(&DestroyEnvironmentBlock)> ownedEnvironment(environment, DestroyEnvironmentBlock);
    wchar_t desktop[] = L"winsta0\\default";
    STARTUPINFOW startup{sizeof(startup)};
    startup.lpDesktop = desktop;
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION info{};
    const auto directory = std::filesystem::path(expected).parent_path();
    const auto started = CreateProcessAsUserW(launchToken.get(), expected.c_str(), command.data(), nullptr, nullptr,
        FALSE, CREATE_UNICODE_ENVIRONMENT, ownedEnvironment.get(), directory.c_str(), &startup, &info);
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

bool stopping(HANDLE stop) { return WaitForSingleObject(stop, 0) != WAIT_TIMEOUT; }

bool handoff_worker(HANDLE pipe, HANDLE stop, OVERLAPPED& io, DWORD pid) {
    if (stopping(stop)) return false;
    DWORD bytes{};
    ResetEvent(io.hEvent);
    const bool replied = WriteFile(pipe, &pid, sizeof(pid), &bytes, &io) ||
                         finish_io(pipe, stop, io, bytes, 3000);
    if (!replied || bytes != sizeof(pid) || stopping(stop)) return false;

    BYTE acknowledgement{};
    ResetEvent(io.hEvent);
    const bool received = ReadFile(pipe, &acknowledgement, sizeof(acknowledgement), &bytes, &io) ||
                          finish_io(pipe, stop, io, bytes, 3000);
    return received && bytes == sizeof(acknowledgement) && acknowledgement == 1 && !stopping(stop);
}

void WINAPI service_main(DWORD, wchar_t**) {
    ServiceState state;
    state.stop.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!state.stop) return;
    state.status = RegisterServiceCtrlHandlerExW(serviceName, control, &state);
    if (!state.status) return;
    const auto directory = std::filesystem::path(image_path(GetCurrentProcess())).parent_path();
    if (directory.empty()) { report(state, SERVICE_STOPPED, ERROR_BAD_PATHNAME); return; }
    const auto expected = (directory / L"FW3Transfer.exe").wstring();
    const auto cli = directory / L"fw3lan.exe";
    PSECURITY_DESCRIPTOR security{};
    // Interactive callers can request the fixed helper, but they cannot create additional pipe instances.
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:P(A;;GA;;;SY)(A;;0x12019b;;;IU)S:(ML;;NW;;;ME)", SDDL_REVISION_1, &security, nullptr)) {
        report(state, SERVICE_STOPPED, GetLastError());
        return;
    }
    LocalMemory ownedSecurity(security, LocalFree);
    SECURITY_ATTRIBUTES access{sizeof(access), ownedSecurity.get(), FALSE};
    Handle pipe(CreateNamedPipeW(servicePipe, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_REJECT_REMOTE_CLIENTS, 1, sizeof(DWORD), sizeof(HostRequest), 0, &access));
    const auto pipeError = pipe.get() == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
    ownedSecurity.reset();
    if (pipe.get() == INVALID_HANDLE_VALUE) {
        pipe.release();
        report(state, SERVICE_STOPPED, pipeError);
        return;
    }
    Handle completion(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!completion) {
        report(state, SERVICE_STOPPED, GetLastError());
        return;
    }
    report(state, SERVICE_RUNNING);
    while (!stopping(state.stop.get())) {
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
        std::array<std::byte, sizeof(request)> packet{};
        DWORD pid{};
        Handle process;
        if (!stopping(state.stop.get()) &&
            (ReadFile(pipe.get(), packet.data(), static_cast<DWORD>(packet.size()), &bytes, &io) ||
             finish_io(pipe.get(), state.stop.get(), io, bytes, 3000)) && !stopping(state.stop.get())) {
            try {
                if (bytes == sizeof(request)) {
                    std::memcpy(&request, packet.data(), sizeof(request));
                    process = create_host(pipe.get(), expected, request, pid);
                    if (process && !start_consent_worker(pid, request.event.data(), state.stop.get())) {
                        TerminateProcess(process.get(), 1);
                        process.reset();
                        pid = 0;
                    }
                } else if (bytes == sizeof(GamepadRequest)) {
                    GamepadRequest gamepad{};
                    std::memcpy(&gamepad, packet.data(), sizeof(gamepad));
                    process = create_gamepad_worker(pipe.get(), cli, gamepad, pid);
                }
            } catch (...) {
                if (process) TerminateProcess(process.get(), 1);
                process.reset();
                pid = 0;
            }
        }
        if (!handoff_worker(pipe.get(), state.stop.get(), io, pid) && process)
            TerminateProcess(process.get(), 1);
        DisconnectNamedPipe(pipe.get());
    }
    report(state, SERVICE_STOPPED);
}
} // namespace

int wmain() {
    SERVICE_TABLE_ENTRYW entries[]{{const_cast<wchar_t*>(serviceName), service_main}, {nullptr, nullptr}};
    return StartServiceCtrlDispatcherW(entries) ? 0 : static_cast<int>(GetLastError());
}
