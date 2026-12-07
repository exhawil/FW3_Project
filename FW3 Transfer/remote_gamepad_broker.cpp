#include "remote_gamepad_broker.hpp"

#include "remote_games.hpp"
#include "remote_secure_protocol.hpp"
#include "transfer.hpp"

#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <softpub.h>
#include <wintrust.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <type_traits>

namespace fw3::transfer::remote {
namespace {

enum class Command : std::uint8_t { begin, report, finish };
struct Packet {
    Command command{};
    GamepadReport report{};
};
static_assert(sizeof(Packet) == 1 + gamepadReportBytes);

constexpr wchar_t pipePrefix[] = L"\\\\.\\pipe\\FW3TransferGamepad-";
constexpr DWORD approvalWait = 30'000, driverWait = 12'000, pipeWait = 1500;

std::filesystem::path image_path(HANDLE process) {
    std::wstring path(32768, L'\0');
    auto size = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(process, 0, path.data(), &size)) return {};
    path.resize(size);
    return path;
}

std::filesystem::path installed_program() {
    PWSTR path{};
    if (FAILED(SHGetKnownFolderPath(FOLDERID_ProgramFilesX64, 0, nullptr, &path)))
        throw Error{L"FW3 Transfer 설치 경로를 확인할 수 없습니다."};
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> root(path, CoTaskMemFree);
    return std::filesystem::path(root.get()) / L"FW3 Transfer" / L"fw3lan.exe";
}

[[nodiscard]] bool same_file(const std::filesystem::path& a, const std::filesystem::path& b) {
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

std::wstring pipe_name(std::wstring_view tag) {
    GUID parsed{};
    if (tag.size() != 38 || tag.front() != L'{' || tag.back() != L'}' ||
        FAILED(CLSIDFromString(std::wstring(tag).c_str(), &parsed)))
        throw Error{L"게임패드 연결 식별자가 올바르지 않습니다."};
    return pipePrefix + std::wstring(tag);
}

bool trusted_library(const std::filesystem::path& path) {
    WINTRUST_FILE_INFO file{sizeof(file), path.c_str()};
    WINTRUST_DATA options{sizeof(options)};
    options.dwUIChoice = WTD_UI_NONE;
    options.fdwRevocationChecks = WTD_REVOKE_NONE;
    options.dwUnionChoice = WTD_CHOICE_FILE;
    options.pFile = &file;
    options.dwStateAction = WTD_STATEACTION_VERIFY;
    options.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;
    GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const auto result = WinVerifyTrust(nullptr, &policy, &options);
    options.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &policy, &options);
    return result == ERROR_SUCCESS;
}

SecureHandle request_worker(const wchar_t (&tag)[39]) {
    const auto manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!manager) return {};
    const auto service = OpenServiceW(manager, serviceName, SERVICE_QUERY_STATUS);
    SERVICE_STATUS_PROCESS status{};
    DWORD needed{};
    const bool running = service && QueryServiceStatusEx(service, SC_STATUS_PROCESS_INFO,
        reinterpret_cast<BYTE*>(&status), sizeof(status), &needed) && status.dwCurrentState == SERVICE_RUNNING;
    if (service) CloseServiceHandle(service);
    CloseServiceHandle(manager);
    if (!running) return {};
    const auto connection = CreateFileW(servicePipe, FILE_READ_DATA | FILE_WRITE_DATA | SYNCHRONIZE, 0, nullptr,
        OPEN_EXISTING, FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    if (connection == INVALID_HANDLE_VALUE) return {};
    const SecureHandle pipe(connection);
    ULONG server{};
    if (!GetNamedPipeServerProcessId(pipe.get(), &server) || server != status.dwProcessId) return {};
    ConsentPipeIo io;
    GamepadRequest request;
    std::ranges::copy(tag, request.tag.begin());
    DWORD pid{};
    if (!io.transfer(pipe.get(), true, &request, sizeof(request), 3000) ||
        !io.transfer(pipe.get(), false, &pid, sizeof(pid), 3000)) return {};
    SecureHandle worker(pid ? OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr);
    BYTE acknowledge = worker ? 1 : 0;
    if (!io.transfer(pipe.get(), true, &acknowledge, sizeof(acknowledge), 3000)) return {};
    return worker;
}

class Driver {
public:
    explicit Driver(const std::filesystem::path& program) {
        const auto dll = program.parent_path() / L"Gamepad" / L"DuoController.dll";
        if (!trusted_library(dll))
            throw Error{L"신뢰할 수 있는 FW3 게임패드 드라이버 서명이 필요합니다."};
        library_.reset(LoadLibraryExW(dll.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
                                                         LOAD_LIBRARY_SEARCH_SYSTEM32));
        if (!library_) throw Error{L"FW3 게임패드 드라이버를 열 수 없습니다."};
        const auto sessionScopeVersion = function<std::uint32_t(WINAPI*)()>("Fw3Controller_SessionScopeVersion");
        if (sessionScopeVersion() != 1) throw Error{L"게임 세션에 한정하는 FW3 게임패드 드라이버가 필요합니다."};
        const auto initialize = function<Initialize>("DuoController_Initialize");
        uninitialize_ = function<Initialize>("DuoController_Uninitialize");
        create_ = function<Create>("DuoController_CreateController");
        remove_ = function<Remove>("DuoController_RemoveController");
        send_ = function<Send>("DuoController_SendReport");
        if (FAILED(initialize())) throw Error{L"FW3 게임패드 드라이버를 초기화할 수 없습니다."};
    }

    ~Driver() {
        finish();
        uninitialize_();
    }

    [[nodiscard]] bool begin() {
        if (controller_) return false;
        if (FAILED(create_(0, nullptr, nullptr, &controller_))) {
            finish();
            return false;
        }
        if (controller_ && report({})) return true;
        finish();
        return false;
    }

    [[nodiscard]] bool report(const GamepadReport& state) {
        if (!controller_ || !valid_gamepad_report(state)) return false;
        auto data = xbox_hid_report(state);
        return SUCCEEDED(send_(controller_, data.data()));
    }

    void finish() noexcept {
        if (!controller_) return;
        (void)report({});
        remove_(controller_);
        controller_ = nullptr;
    }

private:
    struct ModuleCloser { void operator()(HMODULE module) const noexcept { FreeLibrary(module); } };
    using Initialize = HRESULT(WINAPI*)();
    using Vibration = void(WINAPI*)(void*, void*, void*);
    using Create = HRESULT(WINAPI*)(int, Vibration, void*, void**);
    using Remove = HRESULT(WINAPI*)(void*);
    using Send = HRESULT(WINAPI*)(void*, void*);
    std::unique_ptr<std::remove_pointer_t<HMODULE>, ModuleCloser> library_;
    Initialize uninitialize_{};
    Create create_{};
    Remove remove_{};
    Send send_{};
    void* controller_{};

    template<class Fn> Fn function(const char* name) {
        if (const auto address = GetProcAddress(library_.get(), name)) return reinterpret_cast<Fn>(address);
        throw Error{L"FW3 게임패드 드라이버의 버전이 올바르지 않습니다."};
    }
};

} // namespace

struct GamepadBroker::State {
    const GameSession& session;
    SecureHandle pipe, worker;
    ConsentPipeIo io;
    bool engaged{};

    explicit State(const GameSession& value) : session(value) {}

    bool send(Command command, const GamepadReport& report = {}) noexcept {
        Packet packet{command, report};
        return pipe && io.transfer(pipe.get(), true, &packet, sizeof(packet), pipeWait, worker.get());
    }
};

GamepadBroker::GamepadBroker(const GameSession& session, bool useService) : state_(std::make_unique<State>(session)) {
    const auto program = installed_program();
    if (!same_file(program, image_path(GetCurrentProcess())) ||
        !std::filesystem::exists(program.parent_path() / L"Gamepad" / L"DuoController.dll"))
        throw Error{L"설치된 FW3 Transfer 게임패드 구성 요소가 필요합니다."};
    GUID id{};
    wchar_t tag[39]{};
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, tag, std::size(tag)))
        throw Error{L"게임패드 연결 식별자를 만들 수 없습니다."};
    const auto name = pipe_name(tag);
    PSECURITY_DESCRIPTOR descriptor{};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;GA;;;SY)(A;;GRGW;;;BA)",
            SDDL_REVISION_1, &descriptor, nullptr))
        throw Error{L"게임패드 연결 권한을 설정할 수 없습니다."};
    SECURITY_ATTRIBUTES access{sizeof(access), descriptor, FALSE};
    const auto pipe = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED |
        FILE_FLAG_FIRST_PIPE_INSTANCE, PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_REJECT_REMOTE_CLIENTS,
        1, 1024, 1024, 0, &access);
    LocalFree(descriptor);
    if (pipe == INVALID_HANDLE_VALUE) throw Error{L"로컬 게임패드 연결을 만들 수 없습니다."};
    state_->pipe.reset(pipe);
    if (!session.active()) throw Error{L"별도로 활성화된 게임 세션을 찾을 수 없습니다."};
    if (useService) {
        state_->worker = request_worker(tag);
        if (!state_->worker) throw Error{L"게임 계정의 패드 승인과 FW3 Transfer 서비스를 확인하세요."};
    } else {
        const auto arguments = L"--gamepad-worker " + std::to_wstring(GetCurrentProcessId()) + L" " + tag;
        SHELLEXECUTEINFOW launch{sizeof(launch)};
        launch.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
        launch.lpVerb = L"runas";
        launch.lpFile = program.c_str();
        launch.lpParameters = arguments.c_str();
        launch.nShow = SW_HIDE;
        if (!ShellExecuteExW(&launch) || !launch.hProcess)
            throw Error{L"게임 계정에서 게임패드 초기화에 대한 관리자 승인을 완료하세요."};
        state_->worker.reset(launch.hProcess);
    }
    if (!state_->io) throw Error{L"게임패드 연결을 초기화할 수 없습니다."};
    const auto worker = state_->worker.get();
    DWORD bytes{};
    auto* io = state_->io.reset();
    if (!ConnectNamedPipe(pipe, io) && GetLastError() != ERROR_PIPE_CONNECTED &&
        !state_->io.finish(pipe, bytes, approvalWait, worker))
        throw Error{L"게임패드 보조 프로세스에 연결할 수 없습니다."};
    ULONG peer{};
    if (!GetNamedPipeClientProcessId(pipe, &peer) || peer != GetProcessId(state_->worker.get()))
        throw Error{L"게임패드 연결의 Windows 프로세스를 확인할 수 없습니다."};
    unsigned char ready{};
    if (!state_->io.transfer(pipe, false, &ready, sizeof(ready), driverWait, worker) || ready != 1)
        throw Error{L"게임패드 드라이버를 열 수 없습니다. 패키지와 게시자 인증서를 확인하세요."};
}

GamepadBroker::~GamepadBroker() { finish(); }

void GamepadBroker::begin() {
    unsigned char reply{};
    if (state_->engaged || !state_->session.active() || !state_->send(Command::begin) ||
        !state_->io.transfer(state_->pipe.get(), false, &reply, sizeof(reply), driverWait, state_->worker.get())) {
        state_->pipe.reset();
        throw Error{L"게임패드 보조 프로세스가 응답하지 않습니다."};
    }
    if (reply != 1) throw Error{L"게임 세션 전용 가상 패드를 만들 수 없습니다."};
    state_->engaged = true;
}

void GamepadBroker::report(const GamepadReport& report) {
    if (!state_->engaged || !state_->session.active() || !state_->send(Command::report, report))
        throw Error{L"게임 세션 전용 패드에 입력을 보낼 수 없습니다."};
}

void GamepadBroker::finish() noexcept {
    if (!state_->engaged) return;
    state_->engaged = false;
    unsigned char reply{};
    if (!state_->send(Command::finish) ||
        !state_->io.transfer(state_->pipe.get(), false, &reply, sizeof(reply), pipeWait, state_->worker.get()) || reply != 1)
        state_->pipe.reset();
}

int run_gamepad_worker(DWORD parentId, std::wstring_view tag) {
    const auto session = GameSession::gamepad_worker();
    const auto program = installed_program();
    if (!same_file(program, image_path(GetCurrentProcess()))) return ERROR_ACCESS_DENIED;
    const SecureHandle parent(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, parentId));
    DWORD parentSession{}, currentSession{};
    if (!parent || !same_file(program, image_path(parent.get())) ||
        !ProcessIdToSessionId(parentId, &parentSession) || !ProcessIdToSessionId(GetCurrentProcessId(), &currentSession) ||
        parentSession != currentSession) return ERROR_ACCESS_DENIED;
    const auto name = pipe_name(tag);
    const auto handle = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return ERROR_ACCESS_DENIED;
    const SecureHandle pipe(handle);
    ULONG peer{};
    if (!GetNamedPipeServerProcessId(handle, &peer) || peer != parentId) return ERROR_ACCESS_DENIED;
    Driver driver(program);
    ConsentPipeIo io;
    unsigned char ready = 1;
    if (!io.transfer(handle, true, &ready, sizeof(ready), pipeWait, parent.get())) return ERROR_BROKEN_PIPE;
    bool controlsHeld{};
    while (session.active()) {
        Packet packet;
        if (!io.transfer(handle, false, &packet, sizeof(packet), controlsHeld ? 1000 : INFINITE, parent.get()) ||
            !session.active())
            break;
        unsigned char reply{};
        switch (packet.command) {
        case Command::begin: reply = driver.begin() ? 1 : 0; break;
        case Command::report:
            if (!driver.report(packet.report)) return ERROR_INVALID_DATA;
            controlsHeld = std::ranges::any_of(packet.report, [](char value) { return value != 0; });
            continue;
        case Command::finish: driver.finish(); controlsHeld = false; reply = 1; break;
        default: return ERROR_INVALID_DATA;
        }
        if (!io.transfer(handle, true, &reply, sizeof(reply), pipeWait, parent.get())) break;
    }
    return 0;
}

void approve_gamepad_account(std::wstring_view account, bool approved) {
    if (account.empty() || account.size() > 256 || account.find_first_of(L"\\/@") != account.npos)
        throw Error{L"게임 전용 Windows 로컬 계정 이름을 지정하세요."};
    wchar_t machine[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD machineLength = static_cast<DWORD>(std::size(machine));
    if (!GetComputerNameW(machine, &machineLength)) throw Error{L"이 PC의 이름을 확인할 수 없습니다."};
    const auto local = std::wstring(machine, machineLength) + L"\\" + std::wstring(account);
    alignas(SID) BYTE sid[SECURITY_MAX_SID_SIZE]{};
    wchar_t domain[256]{};
    DWORD sidBytes = sizeof(sid), domainLength = static_cast<DWORD>(std::size(domain));
    SID_NAME_USE type{};
    if (!LookupAccountNameW(nullptr, local.c_str(), sid, &sidBytes, domain, &domainLength, &type) ||
        type != SidTypeUser || _wcsicmp(domain, machine) != 0)
        throw Error{L"이 PC에서 게임 전용 로컬 계정을 찾을 수 없습니다."};
    LPWSTR sidString{};
    if (!ConvertSidToStringSidW(sid, &sidString)) throw Error{L"게임 계정의 보안 ID를 확인할 수 없습니다."};
    const auto name = std::unique_ptr<wchar_t, decltype(&LocalFree)>(sidString, LocalFree);
    HKEY key{};
    LONG error = approved
        ? RegCreateKeyExW(HKEY_LOCAL_MACHINE, gamepadApprovalKey, 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY,
                          nullptr, &key, nullptr)
        : RegOpenKeyExW(HKEY_LOCAL_MACHINE, gamepadApprovalKey, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &key);
    if (!approved && error == ERROR_FILE_NOT_FOUND) return;
    if (error == ERROR_SUCCESS) {
        const DWORD allow = 1;
        error = approved ? RegSetValueExW(key, name.get(), 0, REG_DWORD, reinterpret_cast<const BYTE*>(&allow), sizeof(allow))
                         : RegDeleteValueW(key, name.get());
        RegCloseKey(key);
    }
    if (error != ERROR_SUCCESS && (approved || error != ERROR_FILE_NOT_FOUND))
        throw Error{L"관리자 터미널에서 게임 계정의 패드 승인을 변경하세요."};
}

} // namespace fw3::transfer::remote
