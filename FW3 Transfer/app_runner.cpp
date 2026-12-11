#include "app_runner.hpp"
#include "remote_capture.hpp"
#include "remote_games.hpp"
#include "remote_channel.hpp"
#include "remote_input.hpp"
#include "transfer.hpp"

#include <dwmapi.h>
#include <objbase.h>
#include <winioctl.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <cwchar>

namespace fw3::transfer::remote {
namespace {

namespace fs = std::filesystem;
struct CloseHandleDeleter {
    void operator()(void* handle) const noexcept { CloseHandle(handle); }
};
using Handle = std::unique_ptr<void, CloseHandleDeleter>;

Handle inheritable_handle(HANDLE source, DWORD access) {
    const auto process = GetCurrentProcess();
    HANDLE result{};
    if (!DuplicateHandle(process, source, process, &result, access, TRUE, 0)) return {};
    return Handle(result);
}

class InheritedHandleList {
public:
    explicit InheritedHandleList(std::span<HANDLE> handles) {
        SIZE_T bytes{};
        InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
        if (!bytes) return;
        storage_.resize(bytes);
        const auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage_.data());
        if (!InitializeProcThreadAttributeList(list, 1, 0, &bytes)) return;
        list_ = list;
        ready_ = UpdateProcThreadAttribute(list_, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                           handles.data(), handles.size_bytes(), nullptr, nullptr) != FALSE;
    }
    ~InheritedHandleList() { if (list_) DeleteProcThreadAttributeList(list_); }
    InheritedHandleList(const InheritedHandleList&) = delete;
    InheritedHandleList& operator=(const InheritedHandleList&) = delete;
    [[nodiscard]] LPPROC_THREAD_ATTRIBUTE_LIST get() const noexcept { return ready_ ? list_ : nullptr; }

private:
    std::vector<std::byte> storage_;
    LPPROC_THREAD_ATTRIBUTE_LIST list_{};
    bool ready_{};
};

struct GameInputHook {
    DWORD thread{};
    HHOOK native{};
    Handle companion, stop;
    ~GameInputHook() {
        if (native) UnhookWindowsHookEx(native);
        if (stop) SetEvent(stop.get());
    }
};

constexpr wchar_t mappingKey[] = L"FW3_RUNNER_INPUT";
constexpr wchar_t readyKey[] = L"FW3_RUNNER_READY";

fs::path installed_shim() {
    std::array<wchar_t, 32768> path{};
    const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length == path.size()) throw Error{L"FW3 Transfer 설치 위치를 확인할 수 없습니다."};
    return fs::path(path.data()).parent_path() / L"Runner" / L"FW3RunnerInput.dll";
}

bool start_32_bit_hook(GameInputHook& hook, HWND window, HANDLE game) {
    const auto executable = installed_shim().parent_path() / L"FW3RunnerHost32.exe";
    const Handle ready(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    hook.stop.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!ready || !hook.stop) return false;
    const auto childGame = inheritable_handle(game, PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE);
    const auto childReady = inheritable_handle(ready.get(), EVENT_MODIFY_STATE);
    const auto childStop = inheritable_handle(hook.stop.get(), SYNCHRONIZE);
    if (!childGame || !childReady || !childStop) return false;
    HANDLE passed[]{childGame.get(), childReady.get(), childStop.get()};
    const InheritedHandleList attributes(passed);
    if (!attributes.get()) return false;

    auto command = L"\"" + executable.native() + L"\" " + std::to_wstring(HandleToULong(window)) +
        L" " + std::to_wstring(hook.thread);
    for (const auto handle : passed) command += L" " + std::to_wstring(HandleToULong(handle));
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.lpAttributeList = attributes.get();
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE,
                        EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW, nullptr, executable.parent_path().c_str(),
                        &startup.StartupInfo, &process)) return false;
    hook.companion.reset(process.hProcess);
    CloseHandle(process.hThread);
    HANDLE waits[]{ready.get(), hook.companion.get()};
    return WaitForMultipleObjects(2, waits, FALSE, 1500) == WAIT_OBJECT_0;
}

bool name_is(const fs::path& path, const wchar_t* name) {
    return _wcsicmp(path.filename().c_str(), name) == 0;
}

fs::path game_root(const fs::path& executable) {
    auto folder = executable.parent_path();
    if (name_is(folder, L"Win64") && name_is(folder.parent_path(), L"Binaries")) {
        auto project = folder.parent_path().parent_path();
        if (name_is(project, L"End") || fs::exists(project.parent_path() / L"Engine"))
            return project.parent_path();
        return project;
    }
    return folder;
}

void create_junction(const fs::path& link, const fs::path& target) {
    struct Header {
        DWORD tag;
        WORD length, reserved, substituteOffset, substituteLength, printOffset, printLength;
    };
    static_assert(sizeof(Header) == 16);
    const auto printable = fs::canonical(target).wstring();
    const auto substitute = L"\\??\\" + printable;
    const auto bytes = (substitute.size() + printable.size() + 2) * sizeof(wchar_t);
    if (sizeof(Header) + bytes > MAXIMUM_REPARSE_DATA_BUFFER_SIZE)
        throw Error{L"게임 데이터 폴더 경로가 너무 깁니다."};
    std::vector<std::byte> data(sizeof(Header) + bytes);
    const auto substituteBytes = substitute.size() * sizeof(wchar_t);
    const Header header{IO_REPARSE_TAG_MOUNT_POINT, static_cast<WORD>(bytes + 8), 0, 0,
        static_cast<WORD>(substituteBytes), static_cast<WORD>(substituteBytes + sizeof(wchar_t)),
        static_cast<WORD>(printable.size() * sizeof(wchar_t))};
    std::memcpy(data.data(), &header, sizeof(header));
    std::memcpy(data.data() + sizeof(header), substitute.c_str(), substituteBytes + sizeof(wchar_t));
    std::memcpy(data.data() + sizeof(header) + header.printOffset, printable.c_str(),
                header.printLength + sizeof(wchar_t));
    const auto opened = CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (opened == INVALID_HANDLE_VALUE) throw Error{L"게임 데이터 연결 폴더를 열 수 없습니다."};
    const Handle handle(opened);
    DWORD returned{};
    if (!DeviceIoControl(handle.get(), FSCTL_SET_REPARSE_POINT, data.data(), static_cast<DWORD>(data.size()),
                         nullptr, 0, &returned, nullptr))
        throw Error{L"게임 데이터 폴더를 연결할 수 없습니다. NTFS 게임 설치 위치를 확인하세요."};
}

std::vector<wchar_t> game_environment(HANDLE mapping, HANDLE ready) {
    auto* raw = GetEnvironmentStringsW();
    if (!raw) throw Error{L"게임 실행 환경을 읽을 수 없습니다."};
    const std::unique_ptr<wchar_t, decltype(&FreeEnvironmentStringsW)> environment(raw, FreeEnvironmentStringsW);
    std::vector<std::wstring> variables;
    for (auto* end = raw; *end; end += std::wcslen(end) + 1) {
        const std::wstring_view entry(end);
        const auto key = entry.substr(0, entry.find(L'='));
        if (_wcsicmp(std::wstring(key).c_str(), mappingKey) && _wcsicmp(std::wstring(key).c_str(), readyKey))
            variables.emplace_back(entry);
    }
    for (const auto& [key, handle] : {std::pair{mappingKey, mapping}, std::pair{readyKey, ready}})
        variables.emplace_back(std::wstring(key) + L"=" + std::to_wstring(reinterpret_cast<UINT_PTR>(handle)));
    std::ranges::sort(variables, [](const auto& a, const auto& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
    std::vector<wchar_t> result;
    for (const auto& entry : variables) result.insert(result.end(), entry.c_str(), entry.c_str() + entry.size() + 1);
    result.push_back(L'\0');
    return result;
}

} // namespace

struct AppRunner::State {
    struct Entry { fs::path path; bool directory; };
    struct MenuAction { std::uint32_t token; HMENU menu; UINT position, id; };
    struct RelativeInput {
        DWORD processId{};
        Handle process, mapping;
        AppInputState* state{};
        bool connected{};
        bool needs32BitHost{};
        std::vector<std::unique_ptr<GameInputHook>> hooks;
        ~RelativeInput() {
            if (state) InterlockedExchange(&state->inputActive, 0);
            hooks.clear();
            if (state) UnmapViewOfFile(state);
        }
    };
    std::vector<Entry> entries;
    fs::path executable;
    RECT bounds{};
    bool forceFullscreen{};
    Handle mapping, ready;
    AppInputState* pad{};
    HMODULE inputLibrary{};
    std::vector<std::unique_ptr<RelativeInput>> localInputs;
    DWORD relativeThread{};
    HWND window{};
    HWND pointerWindow{}, keyboardWindow{};
    POINT cursor{};
    POINT screenCursor{};
    POINT previousScreen{};
    bool havePreviousScreen{};
    bool pointerInside{};
    unsigned mouseButtons{};
    LONG nextEvent{};
    std::array<LPARAM, 256> heldKeys{};
    std::array<HWND, 256> keyWindows{};
    HWND menuWindow{};
    HMENU menuBar{};
    std::uint32_t menuToken{};
    std::vector<MenuAction> menuActions;
    const UINT inputMessage = RegisterWindowMessageW(runnerMessageName);

    void post(UINT message, WPARAM value, LPARAM position, HWND destination = nullptr) noexcept {
        if (!window) return;
        if (!pad) {
            PostMessageW(destination ? destination : window, message, value, position);
            return;
        }
        if (nextEvent == LONG_MAX) nextEvent = 0;
        const auto sequence = ++nextEvent;
        auto& event = pad->events[sequence % runnerQueueSize];
        InterlockedExchange(&event.sequence, 0);
        event.message = message;
        event.value = value;
        event.position = position;
        InterlockedExchange(&event.sequence, sequence);
        PostMessageW(window, inputMessage, static_cast<WPARAM>(sequence), 0);
    }

    ~State() {
        if (mapping && pad) UnmapViewOfFile(pad);
        localInputs.clear();
        if (inputLibrary) FreeLibrary(inputLibrary);
        for (auto i = entries.rbegin(); i != entries.rend(); ++i) {
            if (i->directory) RemoveDirectoryW(i->path.c_str());
            else DeleteFileW(i->path.c_str());
        }
    }

    void directory(const fs::path& path) {
        if (!fs::create_directory(path)) throw Error{L"전용 게임 실행 폴더를 만들 수 없습니다."};
        entries.push_back({path, true});
    }

    void mirror_level(const fs::path& source, const fs::path& dest, const fs::path& omit, const fs::path& staging) {
        for (const auto& file : fs::directory_iterator(source)) {
            if (file.path() == staging || file.path().filename() == omit ||
                (source == staging.parent_path() && file.path().filename().native().starts_with(L".fw3-input-")))
                continue;
            const auto link = dest / file.path().filename();
            if (file.is_directory()) {
                directory(link);
                create_junction(link, file.path());
            } else if (file.is_regular_file()) {
                fs::create_hard_link(file.path(), link);
                entries.push_back({link, false});
            }
        }
    }
};

AppRunner::AppRunner(const fs::path& file, RECT bounds, bool forceFullscreen) : state_(std::make_unique<State>()) {
    state_->bounds = bounds;
    state_->forceFullscreen = forceFullscreen;
    if (!name_is(file, L"ff7remake_.exe")) return;
    const auto original = fs::canonical(file);
    if (fs::exists(original.parent_path() / L"xinput1_3.dll"))
        throw Error{L"게임에 자체 xinput1_3.dll이 있어 FW3 전용 패드를 연결할 수 없습니다."};
    const auto shim = installed_shim();
    if (!fs::is_regular_file(shim)) throw Error{L"FW3 전용 게임 입력 구성 요소를 찾을 수 없습니다."};
    GUID guid{};
    wchar_t name[39]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, name, std::size(name)))
        throw Error{L"전용 게임 실행 폴더 이름을 만들 수 없습니다."};
    const auto root = game_root(original);
    if (root == root.root_path()) throw Error{L"드라이브 루트가 아닌 게임 설치 폴더의 실행 파일을 등록하세요."};
    const auto staging = root / (std::wstring(L".fw3-input-") + name);
    state_->directory(staging);
    auto source = root;
    auto target = staging;
    for (const auto& part : original.parent_path().lexically_relative(root)) {
        if (part == L".") continue;
        state_->mirror_level(source, target, part, staging);
        source /= part;
        target /= part;
        state_->directory(target);
    }
    state_->mirror_level(source, target, {}, staging);
    fs::copy_file(shim, target / L"xinput1_3.dll");
    state_->entries.push_back({target / L"xinput1_3.dll", false});
    state_->executable = target / original.filename();

    state_->mapping.reset(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(AppInputState), nullptr));
    state_->ready.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (state_->mapping) {
        state_->pad = static_cast<AppInputState*>(MapViewOfFile(state_->mapping.get(), FILE_MAP_WRITE, 0, 0,
                                                                  sizeof(AppInputState)));
    }
    if (!state_->pad || !state_->ready || !state_->inputMessage) throw Error{L"게임 전용 입력 연결을 만들 수 없습니다."};
    state_->pad->signature = runnerInputSignature;
    InterlockedExchange(&state_->pad->inputActive, 1);
}

AppRunner::~AppRunner() = default;

bool AppRunner::has_gamepad() const noexcept { return state_->mapping != nullptr; }
bool AppRunner::relative_input() const noexcept { return state_->pad != nullptr; }
bool AppRunner::force_fullscreen() const noexcept { return state_->forceFullscreen; }

void AppRunner::launch(PROCESS_INFORMATION& process) {
    const auto mapping = inheritable_handle(state_->mapping.get(), FILE_MAP_READ);
    if (!mapping)
        throw Error{L"게임 전용 입력을 읽기 전용으로 연결할 수 없습니다."};
    const auto ready = inheritable_handle(state_->ready.get(), EVENT_MODIFY_STATE);
    if (!ready)
        throw Error{L"게임 전용 입력의 확인 신호를 준비할 수 없습니다."};
    HANDLE passed[]{mapping.get(), ready.get()};
    const InheritedHandleList attributes(passed);
    if (!attributes.get())
        throw Error{L"게임 프로세스에 전용 입력 연결을 전달할 수 없습니다."};
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.lpAttributeList = attributes.get();
    const auto rect = state_->bounds;
    const LONG width = rect.right - rect.left;
    const LONG height = rect.bottom - rect.top;
    startup.StartupInfo.dwFlags = STARTF_USEPOSITION | STARTF_USESHOWWINDOW;
    startup.StartupInfo.wShowWindow = SW_SHOWNOACTIVATE;
    startup.StartupInfo.dwX = static_cast<DWORD>(rect.left);
    startup.StartupInfo.dwY = static_cast<DWORD>(rect.top);
    auto environment = game_environment(mapping.get(), ready.get());
    auto command = L"\"" + state_->executable.native() + L"\" -WinX=" + std::to_wstring(rect.left) +
        L" -WinY=" + std::to_wstring(rect.top);
    if (state_->forceFullscreen) {
        startup.StartupInfo.dwFlags |= STARTF_USESIZE;
        startup.StartupInfo.dwXSize = static_cast<DWORD>(width);
        startup.StartupInfo.dwYSize = static_cast<DWORD>(height);
        command += L" -WINDOWED -ForceRes -ResX=" + std::to_wstring(width) + L" -ResY=" + std::to_wstring(height);
    }
    if (!CreateProcessW(state_->executable.c_str(), command.data(), nullptr, nullptr, TRUE,
                        CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT,
                        environment.data(), state_->executable.parent_path().c_str(), &startup.StartupInfo, &process))
        throw Error{L"등록된 게임을 전용 입력 모드로 실행할 수 없습니다."};
}

void AppRunner::wait_until_ready(HANDLE process) const {
    HANDLE waits[]{state_->ready.get(), process};
    if (WaitForMultipleObjects(static_cast<DWORD>(std::size(waits)), waits, FALSE, 15'000) != WAIT_OBJECT_0)
        throw Error{L"이 실행 파일에서 전용 입력을 확인하지 못했습니다. XInput 1.3을 사용하는 실제 게임 실행 파일을 등록하세요."};
}

void AppRunner::report(const GamepadReport& state) noexcept {
    if (!has_gamepad()) return;
    auto& pad = *state_->pad;
    const auto axes = [&](std::size_t offset) {
        return static_cast<LONG>(gamepad_field(state, offset) | (std::uint32_t{gamepad_field(state, offset + 2)} << 16));
    };
    const LONG buttons = gamepad_field(state, 0);
    const LONG left = axes(4);
    const LONG right = axes(8);
    const LONG triggers = gamepad_field(state, 2);
    if (buttons == pad.buttons && left == pad.leftAxes && right == pad.rightAxes && triggers == pad.triggers) return;
    InterlockedIncrement(&pad.sequence);
    pad.buttons = buttons;
    pad.leftAxes = left;
    pad.rightAxes = right;
    pad.triggers = triggers;
    InterlockedIncrement(&pad.sequence);
}

namespace {
constexpr std::array mouseDown{WM_LBUTTONDOWN, WM_RBUTTONDOWN, WM_MBUTTONDOWN, WM_XBUTTONDOWN, WM_XBUTTONDOWN};
constexpr std::array mouseUp{WM_LBUTTONUP, WM_RBUTTONUP, WM_MBUTTONUP, WM_XBUTTONUP, WM_XBUTTONUP};
constexpr std::array mouseMask{MK_LBUTTON, MK_RBUTTON, MK_MBUTTON, MK_XBUTTON1, MK_XBUTTON2};

WORD read16(std::span<const char> bytes) noexcept {
    return static_cast<WORD>(static_cast<unsigned char>(bytes[0]) |
        (static_cast<unsigned>(static_cast<unsigned char>(bytes[1])) << 8));
}

HWND hit_child(HWND root, POINT screen) noexcept {
    HWND hit = root;
    for (;;) {
        POINT point = screen;
        if (!ScreenToClient(hit, &point)) return hit;
        const auto child = ChildWindowFromPointEx(hit, point, CWP_SKIPINVISIBLE | CWP_SKIPDISABLED | CWP_SKIPTRANSPARENT);
        if (!child || child == hit) return hit;
        hit = child;
    }
}
} // namespace

void AppRunner::release(const RunningGame& game) noexcept {
    auto& s = *state_;
    if (s.window && game.owns(s.window)) {
        for (unsigned key = 0; key < s.heldKeys.size(); ++key) {
            const auto target = s.keyWindows[key];
            if (s.heldKeys[key] && (!target || game.owns(target))) s.post(WM_KEYUP, key, s.heldKeys[key] | 0xc0000000, target);
        }
        for (unsigned button = 0; button < mouseMask.size(); ++button) {
            if (!(s.mouseButtons & mouseMask[button])) continue;
            const auto extra = button >= 3 ? button - 2 : 0;
            if (!s.pointerWindow || game.owns(s.pointerWindow))
                s.post(mouseUp[button], MAKEWPARAM(0, extra), MAKELPARAM(s.cursor.x, s.cursor.y), s.pointerWindow);
        }
    }
    if (s.pad) {
        for (auto& key : s.pad->held) InterlockedExchange(&key, 0);
        InterlockedExchange(&s.pad->mouseButtons, 0);
    }
    report({});
    s.window = nullptr;
    s.pointerWindow = s.keyboardWindow = nullptr;
    s.mouseButtons = 0;
    s.pointerInside = false;
    s.havePreviousScreen = false;
    s.heldKeys.fill(0);
    s.keyWindows.fill(nullptr);
}

bool AppRunner::select_window(const RunningGame& game, HWND window) noexcept {
    auto& s = *state_;
    if (window == s.window && window && game.owns(window)) return true;
    release(game);
    if (s.relativeThread && (!window || GetWindowThreadProcessId(window, nullptr) != s.relativeThread)) {
        InterlockedExchange(&s.pad->inputActive, 0);
        s.pad = nullptr;
        s.relativeThread = 0;
    }
    if (!window || !game.owns(window)) return false;
    s.window = window;
    if (s.pad) {
        RECT client{};
        if (GetClientRect(window, &client)) {
            s.cursor = {client.right / 2, client.bottom / 2};
            s.screenCursor = s.cursor;
            s.pointerInside = ClientToScreen(window, &s.screenCursor) != FALSE;
            InterlockedExchange(&s.pad->cursorX, s.screenCursor.x);
            InterlockedExchange(&s.pad->cursorY, s.screenCursor.y);
        }
    }
    return true;
}

bool AppRunner::set_relative_input(const RunningGame& game, HWND window, bool enabled) {
    auto& s = *state_;
    if (has_gamepad()) return true;
    if (!enabled) {
        release(game);
        if (s.pad) InterlockedExchange(&s.pad->inputActive, 0);
        s.pad = nullptr;
        s.relativeThread = 0;
        return false;
    }
    if (!select_window(game, window)) return false;
    if (s.pad) return true;
    DWORD pid{};
    const DWORD thread = GetWindowThreadProcessId(window, &pid);
    if (!thread || !pid || pid == GetCurrentProcessId()) return false;
    const auto attach = RegisterWindowMessageW(runnerAttachMessageName);
    if (!attach || !s.inputMessage) return false;
    std::erase_if(s.localInputs, [](const auto& item) { return WaitForSingleObject(item->process.get(), 0) == WAIT_OBJECT_0; });
    auto entry = std::ranges::find_if(s.localInputs, [pid](const auto& item) { return item->processId == pid; });
    const bool fresh = entry == s.localInputs.end();
    if (fresh) {
        auto input = std::make_unique<State::RelativeInput>();
        input->processId = pid;
        input->process.reset(OpenProcess(PROCESS_DUP_HANDLE | PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid));
        USHORT targetMachine{}, targetNative{}, hostMachine{}, hostNative{};
        if (!input->process || !IsWow64Process2(input->process.get(), &targetMachine, &targetNative) ||
            !IsWow64Process2(GetCurrentProcess(), &hostMachine, &hostNative)) return false;
        const auto targetArchitecture = targetMachine ? targetMachine : targetNative;
        const auto hostArchitecture = hostMachine ? hostMachine : hostNative;
        input->needs32BitHost = targetArchitecture == IMAGE_FILE_MACHINE_I386 && hostArchitecture == IMAGE_FILE_MACHINE_AMD64;
        if (targetArchitecture != hostArchitecture && !input->needs32BitHost) return false;
        input->mapping.reset(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(AppInputState), nullptr));
        if (!input->process || !input->mapping || !game.owns(window)) return false;
        input->state = static_cast<AppInputState*>(MapViewOfFile(input->mapping.get(), FILE_MAP_WRITE, 0, 0,
                                                               sizeof(AppInputState)));
        if (!input->state) return false;
        input->state->signature = runnerInputSignature;
        s.localInputs.push_back(std::move(input));
        entry = std::prev(s.localInputs.end());
    }
    auto& binding = **entry;
    if (!fresh && !binding.connected) return false;
    std::erase_if(binding.hooks, [](const auto& hook) {
        return hook->companion && WaitForSingleObject(hook->companion.get(), 0) == WAIT_OBJECT_0;
    });
    if (std::ranges::none_of(binding.hooks, [thread](const auto& hook) { return hook->thread == thread; })) {
        if (GetWindowThreadProcessId(window, nullptr) != thread || !game.owns(window)) return false;
        auto hook = std::make_unique<GameInputHook>();
        hook->thread = thread;
        if (binding.needs32BitHost) {
            if (!start_32_bit_hook(*hook, window, binding.process.get())) return false;
        } else {
            if (!s.inputLibrary)
                s.inputLibrary = LoadLibraryExW(installed_shim().c_str(), nullptr,
                    LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!s.inputLibrary) return false;
            const auto procedure = reinterpret_cast<HOOKPROC>(GetProcAddress(s.inputLibrary, "Fw3RunnerInputHook"));
            if (!procedure) return false;
            hook->native = SetWindowsHookExW(WH_GETMESSAGE, procedure, s.inputLibrary, thread);
            if (!hook->native) return false;
        }
        binding.hooks.push_back(std::move(hook));
    }
    if (fresh) {
        const Handle ready(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        const auto current = GetCurrentProcess();
        const auto process = binding.process.get();
        HANDLE read{}, signal{};
        const auto close_remote = [&](HANDLE handle) {
            if (!handle) return;
            HANDLE local{};
            DuplicateHandle(process, handle, current, &local, 0, FALSE,
                            DUPLICATE_SAME_ACCESS | DUPLICATE_CLOSE_SOURCE);
            if (local) CloseHandle(local);
        };
        if (!ready || !DuplicateHandle(current, binding.mapping.get(), process, &read, FILE_MAP_READ, FALSE, 0) ||
            !DuplicateHandle(current, ready.get(), process, &signal, EVENT_MODIFY_STATE, FALSE, 0) ||
            !PostMessageW(window, attach, reinterpret_cast<WPARAM>(read), reinterpret_cast<LPARAM>(signal))) {
            close_remote(read);
            close_remote(signal);
            return false;
        }
        HANDLE waits[]{ready.get(), process};
        if (WaitForMultipleObjects(2, waits, FALSE, 850) != WAIT_OBJECT_0 || !game.owns(window)) return false;
        binding.connected = true;
    }
    release(game);
    s.pad = binding.state;
    s.relativeThread = thread;
    InterlockedExchange(&s.pad->inputActive, 1);
    return select_window(game, window);
}

std::string AppRunner::open_menu(const RunningGame& game, HWND window) {
    auto& s = *state_;
    s.menuActions.clear();
    if (!select_window(game, window) || s.pad || !s.pointerInside || !IsWindowEnabled(window)) return {};
    const HMENU bar = GetMenu(window);
    if (!bar) return {};
    HMENU popup{};
    for (int i = 0, count = GetMenuItemCount(bar); i < count; ++i) {
        RECT item{};
        if (GetMenuItemRect(window, bar, i, &item) && PtInRect(&item, s.screenCursor) &&
            !(GetMenuState(bar, i, MF_BYPOSITION) & (MF_GRAYED | MF_DISABLED))) {
            popup = GetSubMenu(bar, i);
            break;
        }
    }
    if (!popup) return {};
    s.menuWindow = window;
    s.menuBar = bar;
    std::string snapshot;
    const auto add = [&](auto&& self, HMENU menu, unsigned char depth) -> void {
        if (depth >= 8) return;
        for (int i = 0, count = GetMenuItemCount(menu); i < count; ++i) {
            wchar_t title[256]{};
            MENUITEMINFOW info{sizeof(info), MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_SUBMENU | MIIM_STRING};
            info.dwTypeData = title;
            info.cch = ARRAYSIZE(title);
            if (!GetMenuItemInfoW(menu, i, TRUE, &info)) continue;
            const bool separator = (info.fType & MFT_SEPARATOR) != 0;
            if (!separator && !info.cch) continue;
            const auto label = separator ? std::string{} : utf8(std::wstring_view(title, info.cch));
            if (snapshot.size() + 8 + label.size() > appMenuLimit) return;
            const bool disabled = (info.fState & MFS_DISABLED) || (info.hSubMenu && depth == 7);
            const auto flags = (info.hSubMenu ? menuParent : 0) | (disabled ? menuDisabled : 0) |
                               ((info.fState & MFS_CHECKED) ? menuChecked : 0) | (separator ? menuSeparator : 0);
            std::uint32_t token{};
            if (!info.hSubMenu && !separator && !disabled) {
                if (++s.menuToken == 0) ++s.menuToken;
                token = s.menuToken;
                s.menuActions.push_back({token, menu, static_cast<UINT>(i), info.wID});
            }
            snapshot.push_back(static_cast<char>(depth));
            snapshot.push_back(static_cast<char>(flags));
            const auto id = pointer_event(static_cast<std::uint16_t>(token), static_cast<std::uint16_t>(token >> 16));
            snapshot.append(id.data(), id.size());
            snapshot.push_back(static_cast<char>(label.size()));
            snapshot.push_back(static_cast<char>(label.size() >> 8));
            snapshot += label;
            if (info.hSubMenu && !disabled) self(self, info.hSubMenu, static_cast<unsigned char>(depth + 1));
        }
    };
    add(add, popup, 0);
    return snapshot;
}

void AppRunner::choose_menu(const RunningGame& game, HWND window, std::span<const char> data) {
    auto& s = *state_;
    if (data.size() != 4 || window != s.menuWindow || !game.owns(window) ||
        !IsWindowEnabled(window) || GetMenu(window) != s.menuBar) return;
    const auto token = read16(data) | (std::uint32_t{read16(data.subspan(2))} << 16);
    const auto found = std::ranges::find(s.menuActions, token, &State::MenuAction::token);
    if (found == s.menuActions.end()) return;
    const auto action = *found;
    s.menuActions.clear();
    MENUITEMINFOW item{sizeof(item), MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_SUBMENU};
    if (!GetMenuItemInfoW(action.menu, action.position, TRUE, &item) || item.wID != action.id ||
        item.hSubMenu || (item.fType & MFT_SEPARATOR) || (item.fState & MFS_DISABLED)) return;
    MENUINFO style{sizeof(style), MIM_STYLE};
    if (GetMenuInfo(action.menu, &style) && (style.dwStyle & MNS_NOTIFYBYPOS))
        PostMessageW(window, WM_MENUCOMMAND, action.position, reinterpret_cast<LPARAM>(action.menu));
    else if (action.id <= USHRT_MAX)
        PostMessageW(window, WM_COMMAND, MAKEWPARAM(action.id, 0), 0);
}

void AppRunner::apply(const RunningGame& game, HWND window, const Mode& mode, Message message,
                      std::span<const char> data) {
    auto& s = *state_;
    if (message == Message::release) {
        if (!data.empty()) throw std::runtime_error("Invalid app runner release");
        release(game);
        return;
    }
    if (!select_window(game, window)) return;
    switch (message) {
    case Message::relativePointer: {
        if (data.size() != 4) break;
        if (!s.pad) return;
        const auto dx = static_cast<SHORT>(read16(data));
        const auto dy = static_cast<SHORT>(read16(data.subspan(2)));
        if (!dx && !dy) return;
        RECT client{};
        if (!GetClientRect(window, &client) || client.right <= 0 || client.bottom <= 0) return;
        const POINT next{std::clamp(s.cursor.x + dx, 0L, client.right - 1),
                         std::clamp(s.cursor.y + dy, 0L, client.bottom - 1)};
        auto screen = next;
        if (!ClientToScreen(window, &screen)) return;
        s.screenCursor = screen;
        s.pointerInside = true;
        InterlockedExchange(&s.pad->cursorX, screen.x);
        InterlockedExchange(&s.pad->cursorY, screen.y);
        s.post(WM_INPUT, 0, MAKELPARAM(dx, dy));
        if (next.x != s.cursor.x || next.y != s.cursor.y) {
            s.cursor = next;
            s.post(WM_MOUSEMOVE, s.mouseButtons, MAKELPARAM(next.x, next.y));
        }
        return;
    }
    case Message::pointer: {
        if (data.size() != 4) break;
        RECT area{};
        if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &area, sizeof(area))) &&
            !GetWindowRect(window, &area)) return;
        if (area.right <= area.left || area.bottom <= area.top) return;
        const auto width = static_cast<unsigned>(area.right - area.left);
        const auto height = static_cast<unsigned>(area.bottom - area.top);
        const auto picture = app_picture({width, height}, {mode.width, mode.height});
        const unsigned x = read16(data), y = read16(data.subspan(2));
        s.pointerInside = x >= picture.x && x < picture.x + picture.width &&
                          y >= picture.y && y < picture.y + picture.height;
        if (!s.pointerInside && !s.mouseButtons) {
            s.havePreviousScreen = false;
            return;
        }
        const auto mappedX = std::clamp(x, picture.x, picture.x + picture.width - 1) - picture.x;
        const auto mappedY = std::clamp(y, picture.y, picture.y + picture.height - 1) - picture.y;
        POINT point{area.left + static_cast<LONG>(static_cast<std::uint64_t>(mappedX) * width / picture.width),
                    area.top + static_cast<LONG>(static_cast<std::uint64_t>(mappedY) * height / picture.height)};
        if (s.pad) {
            InterlockedExchange(&s.pad->cursorX, point.x);
            InterlockedExchange(&s.pad->cursorY, point.y);
            if (s.havePreviousScreen) {
                const auto dx = point.x - s.previousScreen.x;
                const auto dy = point.y - s.previousScreen.y;
                if (dx || dy) s.post(WM_INPUT, 0, MAKELPARAM(dx, dy));
            }
            s.previousScreen = point;
            s.havePreviousScreen = true;
        }
        s.screenCursor = point;
        if (!s.pad && !s.mouseButtons) s.pointerWindow = hit_child(window, point);
        const auto target = s.pointerWindow ? s.pointerWindow : window;
        if (!game.owns(target) || !ScreenToClient(target, &point)) return;
        s.cursor = point;
        s.post(WM_MOUSEMOVE, s.mouseButtons, MAKELPARAM(point.x, point.y), target);
        return;
    }
    case Message::button: {
        if (data.size() != 2 || (data[1] != 0 && data[1] != 1)) break;
        const auto button = static_cast<unsigned char>(data[0]);
        if (button >= mouseMask.size()) break;
        const bool down = data[1] != 0;
        const auto mask = static_cast<unsigned>(mouseMask[button]);
        if (down == ((s.mouseButtons & mask) != 0) || (down && !s.pointerInside)) return;
        const auto target = s.pointerWindow ? s.pointerWindow : window;
        if (!game.owns(target)) return;
        if (!s.pad && down && button == 0) s.keyboardWindow = target;
        if (down) s.mouseButtons |= mask;
        else s.mouseButtons &= ~mask;
        if (s.pad) InterlockedExchange(&s.pad->mouseButtons, static_cast<LONG>(s.mouseButtons));
        const auto extra = button >= 3 ? button - 2 : 0;
        s.post(down ? mouseDown[button] : mouseUp[button], MAKEWPARAM(s.mouseButtons, extra),
               MAKELPARAM(s.cursor.x, s.cursor.y), target);
        return;
    }
    case Message::wheel: {
        if (data.size() != 3 || (data[2] != 0 && data[2] != 1)) break;
        const auto target = s.pointerWindow ? s.pointerWindow : window;
        if (s.pointerInside && game.owns(target))
            s.post(data[2] ? WM_MOUSEHWHEEL : WM_MOUSEWHEEL, MAKEWPARAM(s.mouseButtons, read16(data)),
                   MAKELPARAM(s.screenCursor.x, s.screenCursor.y), target);
        return;
    }
    case Message::key: {
        if (data.size() != 3 || !data[0] || (data[1] != 0 && data[1] != 1) || (data[2] != 0 && data[2] != 1)) break;
        const auto scan = static_cast<unsigned char>(data[0]);
        const auto layout = GetKeyboardLayout(GetWindowThreadProcessId(window, nullptr));
        const auto key = MapVirtualKeyExW(scan | (data[1] ? 0xe000 : 0), MAPVK_VSC_TO_VK_EX, layout);
        if (!key || key >= s.heldKeys.size()) return;
        const bool down = data[2] != 0;
        auto& held = s.heldKeys[key];
        if (!down && !held) return;
        auto& keyWindow = s.keyWindows[key];
        if (!held) keyWindow = s.keyboardWindow ? s.keyboardWindow : window;
        const LPARAM flags = 1 | (static_cast<LPARAM>(scan) << 16) | (static_cast<LPARAM>(data[1]) << 24);
        const auto transition = down ? (held ? 0x40000000 : 0) : 0xc0000000;
        held = down ? flags : 0;
        if (s.pad) InterlockedExchange(&s.pad->held[key], down);
        if (game.owns(keyWindow)) s.post(down ? WM_KEYDOWN : WM_KEYUP, key, flags | transition, keyWindow);
        if (!down) keyWindow = nullptr;
        return;
    }
    default: break;
    }
    throw std::runtime_error("Invalid app runner input");
}

} // namespace fw3::transfer::remote
