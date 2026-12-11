#include "remote_games.hpp"
#include "app_runner.hpp"
#include "remote_channel.hpp"
#include "transfer.hpp"

#include <appmodel.h>
#include <dwmapi.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <wtsapi32.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <thread>

namespace fw3::transfer::remote {
namespace {

constexpr std::size_t maximumGames = 64;
constexpr std::size_t maximumTitle = 80;
constexpr std::size_t maximumRecord = 32 * 1024;

struct CloseHandleDeleter {
    void operator()(void* handle) const noexcept { CloseHandle(handle); }
};
using Handle = std::unique_ptr<void, CloseHandleDeleter>;

std::filesystem::path catalog_folder(const std::filesystem::path& data) {
    return data / L"Remote Games";
}

class CatalogWriteLock {
public:
    explicit CatalogWriteLock(const std::filesystem::path& folder) {
        std::filesystem::create_directories(folder);
        const auto file = CreateFileW((folder / L".write-lock").c_str(), GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) throw Error{L"원격 게임 목록을 잠글 수 없습니다."};
        file_.reset(file);
        OVERLAPPED region{};
        if (!LockFileEx(file_.get(), LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &region))
            throw Error{L"원격 게임 목록을 잠글 수 없습니다."};
    }

private:
    Handle file_;
};

std::filesystem::path entry_file(const std::filesystem::path& data, std::string_view id) {
    if (!valid_game_id(id)) throw Error{L"게임 ID는 소문자 영문, 숫자, 하이픈으로 1~32자를 사용하세요."};
    return catalog_folder(data) / (wide(id) + L".fw3game");
}

bool valid_title(std::wstring_view title) {
    return !title.empty() && title.size() <= maximumTitle &&
        std::ranges::none_of(title, [](wchar_t ch) { return ch < L' ' || ch == 0x7f; });
}

std::wstring package_family(std::wstring_view application) {
    if (application.empty() || application.size() >= APPLICATION_USER_MODEL_ID_MAX_LENGTH) return {};
    const std::wstring id(application);
    wchar_t family[PACKAGE_FAMILY_NAME_MAX_LENGTH + 1]{};
    wchar_t relative[PACKAGE_RELATIVE_APPLICATION_ID_MAX_LENGTH + 1]{};
    UINT32 familyLength = static_cast<UINT32>(std::size(family)), relativeLength = static_cast<UINT32>(std::size(relative));
    if (ParseApplicationUserModelId(id.c_str(), &familyLength, family, &relativeLength, relative) != ERROR_SUCCESS)
        return {};
    return family;
}

bool valid_application_image(std::wstring_view image) {
    return image.size() > 4 && image.size() < MAX_PATH &&
           image.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_. ") == image.npos &&
           CompareStringOrdinal(image.data() + image.size() - 4, 4, L".exe", 4, TRUE) == CSTR_EQUAL;
}

std::filesystem::path local_executable(const std::filesystem::path& file) {
    const auto& path = file.native();
    if (path.size() < 4 || path[1] != L':' || path[2] != L'\\' ||
        _wcsicmp(file.extension().c_str(), L".exe") != 0)
        throw Error{L"이 PC에 설치된 실행 파일의 전체 .exe 경로를 지정하세요."};
    const HANDLE opened = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE |
        FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (opened == INVALID_HANDLE_VALUE) throw Error{L"등록된 실행 파일을 열 수 없습니다."};
    const Handle handle(opened);
    std::vector<wchar_t> resolved(32768);
    const auto length = GetFinalPathNameByHandleW(handle.get(), resolved.data(), static_cast<DWORD>(resolved.size()),
                                                FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (length < 7 || length >= resolved.size() || resolved[5] != L':' || resolved[6] != L'\\' ||
        std::wstring_view(resolved.data(), 4) != L"\\\\?\\")
        throw Error{L"등록된 실행 파일은 이 PC의 로컬 드라이브에 있어야 합니다."};
    const wchar_t drive[]{resolved[4], resolved[5], resolved[6], L'\0'};
    if (GetDriveTypeW(drive) != DRIVE_FIXED)
        throw Error{L"등록된 실행 파일은 이 PC의 고정 드라이브에 있어야 합니다."};
    const std::filesystem::path target(std::wstring(resolved.data() + 4, length - 4));
    if (_wcsicmp(target.extension().c_str(), L".exe") != 0)
        throw Error{L"등록된 경로가 실행 파일을 가리켜야 합니다."};
    return target;
}

template<class T> bool session_value(DWORD id, WTS_INFO_CLASS field, T& value) noexcept {
    wchar_t* buffer{};
    DWORD bytes{};
    const auto success = WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, id, field, &buffer, &bytes);
    const bool valid = success && bytes >= sizeof(value) && buffer;
    if (valid) std::memcpy(&value, buffer, sizeof(value));
    if (buffer) WTSFreeMemory(buffer);
    return valid;
}

} // namespace

bool valid_game_id(std::string_view id) noexcept {
    return !id.empty() && id.size() <= gameIdLimit && id.front() != '-' &&
           id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") == id.npos;
}

std::vector<AvailableGame> read_game_catalog(Channel& channel) {
    std::vector<char> bytes;
    const auto type = channel.receive(bytes);
    if (type == Message::status) throw Error{wide(std::string(bytes.begin(), bytes.end()))};
    if (type != Message::gameCatalog) throw Error{L"게임 호스트에서 이 뷰어를 허용했는지 확인하세요."};
    std::vector<AvailableGame> entries;
    if (bytes.empty()) return entries;
    std::string_view text(bytes.data(), bytes.size());
    const Error invalid{L"게임 호스트가 올바르지 않은 목록을 보냈습니다."};
    while (!text.empty()) {
        const auto end = text.find('\n');
        if (end == text.npos || entries.size() == maximumGames) throw invalid;
        const auto line = text.substr(0, end);
        text.remove_prefix(end + 1);
        const auto separator = line.find('\t');
        if (separator == line.npos || !valid_game_id(line.substr(0, separator))) throw invalid;
        auto name = wide(line.substr(separator + 1));
        const auto id = line.substr(0, separator);
        if (!valid_title(name) || std::ranges::find(entries, id, &AvailableGame::id) != entries.end()) throw invalid;
        entries.push_back({std::string(id), std::move(name)});
    }
    return entries;
}

std::vector<GameEntry> game_entries(const std::filesystem::path& data) {
    std::vector<GameEntry> entries;
    const auto folder = catalog_folder(data);
    if (!std::filesystem::exists(folder)) return entries;
    for (const auto& file : std::filesystem::directory_iterator(folder)) {
        std::error_code error;
        if (file.path().extension() != L".fw3game" || !file.is_regular_file(error)) continue;
        const auto id = utf8(file.path().stem().native());
        if (!valid_game_id(id) || file.file_size(error) > maximumRecord || error) continue;
        std::ifstream input(file.path(), std::ios::binary);
        std::string title, target, image, extra;
        if (!std::getline(input, title) || !std::getline(input, target)) continue;
        const bool hasOption = static_cast<bool>(std::getline(input, image));
        if (hasOption && std::getline(input, extra)) continue;
        const bool fullscreen = image == "fullscreen=1";
        const bool packaged = hasOption && !fullscreen && image != "fullscreen=0";
        try {
            auto name = wide(title);
            if (!valid_title(name) || target.empty() || target.find('\0') != target.npos) continue;
            auto launch = wide(target);
            if (packaged) {
                auto process = wide(image);
                if (package_family(launch).empty() || !valid_application_image(process)) continue;
                entries.push_back({id, std::move(name), {}, std::move(launch), std::move(process)});
            } else {
                entries.push_back({id, std::move(name), std::filesystem::path(std::move(launch)), {}, {}, fullscreen});
            }
        } catch (const Error&) {
            continue;
        }
        if (entries.size() > maximumGames) throw Error{L"원격 게임은 64개까지 등록할 수 있습니다."};
    }
    std::ranges::sort(entries, {}, &GameEntry::id);
    return entries;
}

static void announce_catalog_change() noexcept {
    const auto window = FindWindowW(L"FW3TransferWindow", nullptr);
    if (!window) return;
    if (const auto message = RegisterWindowMessageW(app_catalog_changed_message)) PostMessageW(window, message, 0, 0);
}

void register_game(const std::filesystem::path& data, const GameEntry& entry) {
    const auto destination = entry_file(data, entry.id);
    if (!valid_title(entry.title)) throw Error{L"게임 표시 이름은 1~80자로 입력하세요."};
    const bool packaged = !entry.applicationId.empty();
    const auto launch = packaged ? entry.applicationId : local_executable(entry.executable).native();
    if (packaged && (package_family(launch).empty() || !valid_application_image(entry.applicationImage)))
        throw Error{L"Microsoft Store 앱 ID와 게임 실행 파일 이름을 지정하세요."};
    const CatalogWriteLock guard(destination.parent_path());
    const auto entries = game_entries(data);
    if (entries.size() >= maximumGames && std::ranges::find(entries, entry.id, &GameEntry::id) == entries.end())
        throw Error{L"원격 게임은 64개까지 등록할 수 있습니다."};
    auto staging = destination;
    staging += L"." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetCurrentThreadId()) + L".tmp";
    std::ofstream output(staging, std::ios::binary | std::ios::trunc);
    output << utf8(entry.title) << '\n' << utf8(launch) << '\n';
    if (packaged) output << utf8(entry.applicationImage) << '\n';
    else output << (entry.forceFullscreen ? "fullscreen=1\n" : "fullscreen=0\n");
    output.close();
    if (!output || !MoveFileExW(staging.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ignored;
        std::filesystem::remove(staging, ignored);
        throw Error{L"원격 게임 등록을 저장할 수 없습니다."};
    }
    announce_catalog_change();
}

void remove_game(const std::filesystem::path& data, std::string_view id) {
    const auto destination = entry_file(data, id);
    if (!std::filesystem::exists(destination.parent_path())) throw Error{L"등록된 게임을 찾을 수 없습니다."};
    const CatalogWriteLock guard(destination.parent_path());
    if (!std::filesystem::remove(destination)) throw Error{L"등록된 게임을 찾을 수 없습니다."};
    announce_catalog_change();
}

GameSession::GameSession() : GameSession(false) {}

GameSession GameSession::console() { return GameSession(false, true); }

GameSession GameSession::gamepad_worker() { return GameSession(true); }

GameSession::GameSession(bool requireElevation, bool local) : local_(local) {
    HANDLE opened{};
    TOKEN_ELEVATION elevation{};
    DWORD bytes{};
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &opened))
        throw Error{L"게임 계정의 권한을 확인할 수 없습니다."};
    const Handle token(opened);
    if (!GetTokenInformation(token.get(), TokenElevation, &elevation, sizeof(elevation), &bytes) ||
        (elevation.TokenIsElevated != 0) != requireElevation)
        throw Error{requireElevation ? L"게임패드 장치 초기화에 Windows 관리자 승인이 필요합니다." :
                                      L"게임 호스트는 게임 계정에서 관리자 권한 없이 시작하세요."};
    USHORT protocol{};
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session_) ||
        !session_value(session_, WTSClientProtocolType, protocol) || protocol != (local ? 0 : 2) || !active())
        throw Error{local ? L"일반 게임 호스트는 이 PC의 활성 Windows 로그인에서 시작하세요." :
                           L"게임 호스트는 물리 콘솔과 별도로 활성화된 RDP 세션에서 시작해야 합니다."};
}

bool GameSession::active() const noexcept {
    const DWORD console = WTSGetActiveConsoleSessionId();
    WTS_CONNECTSTATE_CLASS state{};
    return session_ && console && console != 0xffffffff && (session_ == console) == local_ &&
           session_value(session_, WTSConnectState, state) && state == WTSActive;
}

struct RunningGame::State {
    const GameSession& session;
    Handle job, applicationProcess;
    std::wstring family, image;
    FILETIME activated{};
    DWORD processId{}, sessionId{};

    explicit State(const GameSession& value) : session(value) {}
};

namespace {

bool activate_packaged_game(PCWSTR id, DWORD& processId) {
    const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(init) && init != RPC_E_CHANGED_MODE) return false;
    struct Uninitialize {
        bool owned;
        ~Uninitialize() { if (owned) CoUninitialize(); }
    } apartment{SUCCEEDED(init)};
    Microsoft::WRL::ComPtr<IApplicationActivationManager> activation;
    if (FAILED(CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_LOCAL_SERVER,
                                IID_PPV_ARGS(&activation)))) return false;
    CoAllowSetForegroundWindow(activation.Get(), nullptr);
    return SUCCEEDED(activation->ActivateApplication(id, nullptr, AO_NOERRORUI, &processId));
}

bool is_packaged_game(HANDLE process, std::wstring_view family, std::wstring_view image, FILETIME activated) noexcept {
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(process, &created, &exited, &kernel, &user) || CompareFileTime(&created, &activated) < 0)
        return false;
    wchar_t processFamily[PACKAGE_FAMILY_NAME_MAX_LENGTH + 1]{};
    UINT32 length = static_cast<UINT32>(std::size(processFamily));
    if (GetPackageFamilyName(process, &length, processFamily) != ERROR_SUCCESS ||
        CompareStringOrdinal(processFamily, -1, family.data(), static_cast<int>(family.size()), TRUE) != CSTR_EQUAL)
        return false;
    wchar_t path[32768]{};
    DWORD pathLength = static_cast<DWORD>(std::size(path));
    if (!QueryFullProcessImageNameW(process, 0, path, &pathLength)) return false;
    const std::wstring_view full(path, pathLength);
    const auto name = full.substr(full.find_last_of(L'\\') + 1);
    return CompareStringOrdinal(name.data(), static_cast<int>(name.size()), image.data(),
                                static_cast<int>(image.size()), TRUE) == CSTR_EQUAL;
}

} // namespace

RunningGame::RunningGame(const GameSession& session, const GameEntry& entry, AppRunner* runner)
    : state_(std::make_unique<State>(session)) {
    if (!entry.applicationId.empty()) {
        state_->family = package_family(entry.applicationId);
        state_->image = entry.applicationImage;
        DWORD activated{}, activatedSession{};
        GetSystemTimePreciseAsFileTime(&state_->activated);
        if (state_->family.empty() || !valid_application_image(state_->image) || !session.active() ||
            !ProcessIdToSessionId(GetCurrentProcessId(), &state_->sessionId) ||
            !activate_packaged_game(entry.applicationId.c_str(), activated) || !activated ||
            !ProcessIdToSessionId(activated, &activatedSession) || activatedSession != state_->sessionId)
            throw Error{L"게임 전용 Windows 계정에서 등록된 Microsoft Store 앱을 시작할 수 없습니다."};
        return;
    }
    const auto file = local_executable(entry.executable);
    const auto folder = file.parent_path();
    state_->job.reset(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!state_->job || !SetInformationJobObject(state_->job.get(), JobObjectExtendedLimitInformation,
                                                &limits, sizeof(limits)))
        throw Error{L"게임 실행 범위를 설정할 수 없습니다."};
    STARTUPINFOW startup{sizeof(startup)};
    wchar_t desktop[] = L"winsta0\\default";
    startup.lpDesktop = desktop;
    if (runner) {
        startup.dwFlags = STARTF_USESHOWWINDOW;
        startup.wShowWindow = SW_SHOWNOACTIVATE;
    }
    PROCESS_INFORMATION result{};
    auto command = L"\"" + file.native() + L"\"";
    if (!session.active())
        throw Error{L"게임 전용 세션에서 등록된 실행 파일을 시작할 수 없습니다."};
    if (runner && runner->has_gamepad()) runner->launch(result);
    else if (!CreateProcessW(file.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED,
                             nullptr, folder.c_str(), &startup, &result))
        throw Error{L"게임 전용 세션에서 등록된 실행 파일을 시작할 수 없습니다."};
    Handle process(result.hProcess);
    const Handle thread(result.hThread);
    if (!AssignProcessToJobObject(state_->job.get(), process.get()) ||
        !session.active() || ResumeThread(thread.get()) == static_cast<DWORD>(-1)) {
        TerminateProcess(process.get(), ERROR_CANCELLED);
        throw Error{L"게임 전용 세션에 등록한 게임을 연결할 수 없습니다."};
    }
    if (runner && runner->has_gamepad()) {
        try { runner->wait_until_ready(process.get()); }
        catch (...) {
            TerminateJobObject(state_->job.get(), ERROR_CANCELLED);
            WaitForSingleObject(process.get(), 3000);
            throw;
        }
        state_->applicationProcess = std::move(process);
    }
}

RunningGame::~RunningGame() {
    if (state_->job && state_->applicationProcess) {
        TerminateJobObject(state_->job.get(), ERROR_CANCELLED);
        WaitForSingleObject(state_->applicationProcess.get(), 3000);
        return;
    }
    if (state_->applicationProcess && state_->session.active() &&
        WaitForSingleObject(state_->applicationProcess.get(), 0) == WAIT_TIMEOUT) {
        EnumWindows([](HWND window, LPARAM context) -> BOOL {
            const auto& game = *reinterpret_cast<const RunningGame*>(context);
            if (game.owns(window) && IsWindowVisible(window) && !GetWindow(window, GW_OWNER))
                PostMessageW(window, WM_CLOSE, 0, 0);
            return TRUE;
        }, reinterpret_cast<LPARAM>(this));
    }
}

bool RunningGame::owns(HWND window) const noexcept {
    DWORD processId{};
    GetWindowThreadProcessId(window, &processId);
    if (!processId) return false;
    if (!state_->job) return processId == state_->processId && state_->applicationProcess &&
                             WaitForSingleObject(state_->applicationProcess.get(), 0) == WAIT_TIMEOUT;
    const Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId));
    BOOL member{};
    return process && IsProcessInJob(process.get(), state_->job.get(), &member) && member;
}

namespace {
long long capture_area(HWND window, bool primary = true) noexcept {
    RECT size{};
    if (!IsWindowVisible(window) || IsIconic(window) || !GetClientRect(window, &size) ||
        size.right < (primary ? 320 : 1) || size.bottom < (primary ? 200 : 1)) return 0;
    DWORD cloaked{};
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return 0;
    return static_cast<long long>(size.right) * size.bottom;
}

bool primary_surface(HWND window) noexcept {
    const auto extended = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if (extended & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_DLGMODALFRAME)) return false;
    const auto owner = GetWindow(window, GW_OWNER);
    if (!owner || (extended & WS_EX_APPWINDOW)) return true;
    // A framework can put its task window under a hidden owner. An owned popup
    // with no title bar is transient and cannot establish the app's layout.
    return !capture_area(owner, false) && (GetWindowLongPtrW(window, GWL_STYLE) & WS_CAPTION) == WS_CAPTION;
}
} // namespace

RunningGame::Windows RunningGame::windows(HWND primary, HWND current, bool captureClosed) const {
    const auto visible = [this](HWND window) { return window && capture_area(window, false) && owns(window); };
    if (primary && !IsWindow(primary)) primary = nullptr;
    if (!visible(primary)) {
        const auto candidates = capture_windows();
        if (candidates.empty()) return {primary, nullptr};
        primary = candidates.front().window;
    }
    if (!IsWindowEnabled(primary)) {
        // Apps can give the main window and its dialogs a shared, hidden owner.
        for (auto owner = primary; owner && owns(owner); owner = GetWindow(owner, GW_OWNER)) {
            const auto popup = GetWindow(owner, GW_ENABLEDPOPUP);
            if (popup != owner && visible(popup)) return {primary, popup};
        }
    }
    if (!state_->session.local()) {
        const HWND foreground = GetForegroundWindow();
        if (visible(foreground)) return {primary, foreground};
        if (!captureClosed && visible(current)) return {primary, current};
    }
    return {primary, primary};
}

bool RunningGame::running() const noexcept {
    if (!state_->job) return !state_->applicationProcess ||
        WaitForSingleObject(state_->applicationProcess.get(), 0) == WAIT_TIMEOUT;
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting{};
    return QueryInformationJobObject(state_->job.get(), JobObjectBasicAccountingInformation,
                                     &accounting, sizeof(accounting), nullptr) && accounting.ActiveProcesses != 0;
}

std::vector<RunningGame::CaptureWindow> RunningGame::capture_windows() const {
    std::vector<CaptureWindow> candidates;
    struct Search { const RunningGame& game; std::vector<CaptureWindow>& candidates; } search{*this, candidates};
    EnumWindows([](HWND win, LPARAM context) -> BOOL {
        auto& result = *reinterpret_cast<Search*>(context);
        // Some Win32 apps own their visible main window through a zero-sized window.
        const auto size = capture_area(win);
        if (!size) return TRUE;
        auto& state = *result.game.state_;
        if (state.session.local() && !primary_surface(win)) return TRUE;
        if (!state.job && !state.applicationProcess) {
            DWORD pid{}, session{};
            GetWindowThreadProcessId(win, &pid);
            if (!pid || !ProcessIdToSessionId(pid, &session) || session != state.sessionId) return TRUE;
            Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid));
            if (!process || !is_packaged_game(process.get(), state.family, state.image, state.activated)) return TRUE;
            state.applicationProcess = std::move(process);
            state.processId = pid;
        }
        if (result.game.owns(win)) result.candidates.push_back({win, size});
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    std::ranges::sort(candidates, std::greater{}, &CaptureWindow::area);
    return candidates;
}

HWND RunningGame::window(std::stop_token stop, const std::function<bool(HWND)>& startCapture) const {
    using namespace std::chrono_literals;
    const auto deadline = std::chrono::steady_clock::now() + (state_->job ? 25s : 120s);
    bool foundWindow{};
    while (!stop.stop_requested() && state_->session.active() && std::chrono::steady_clock::now() < deadline) {
        for (const auto& candidate : capture_windows()) {
            foundWindow = true;
            if (stop.stop_requested()) return nullptr;
            if (startCapture(candidate.window)) return candidate.window;
        }
        if (!running()) break;
        std::this_thread::sleep_for(100ms);
    }
    if (stop.stop_requested()) return nullptr;
    throw Error{foundWindow ? L"게임 창이 열렸지만 캡처할 수 있는 영상이 준비되지 않았습니다. 게임을 창 모드 또는 테두리 없는 창 모드로 설정한 뒤 다시 연결하세요."
                            : L"실행한 게임 창을 찾을 수 없습니다."};
}

} // namespace fw3::transfer::remote
