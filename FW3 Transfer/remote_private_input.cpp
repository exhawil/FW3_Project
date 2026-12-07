#include "remote_private_input.hpp"
#include "transfer.hpp"

#include <objbase.h>
#include <winioctl.h>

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

constexpr wchar_t mappingKey[] = L"FW3_PRIVATE_PAD_HANDLE";
constexpr wchar_t readyKey[] = L"FW3_PRIVATE_PAD_READY";

fs::path installed_shim() {
    std::array<wchar_t, 32768> path{};
    const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length == path.size()) throw Error{L"FW3 Transfer 설치 위치를 확인할 수 없습니다."};
    return fs::path(path.data()).parent_path() / L"GameInput" / L"FW3GameInput.dll";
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

struct PrivateGameInput::State {
    struct Entry { fs::path path; bool directory; };
    std::vector<Entry> entries;
    fs::path executable;
    RECT bounds{};
    Handle mapping, ready;
    PrivatePadState* pad{};

    ~State() {
        if (pad) UnmapViewOfFile(pad);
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

PrivateGameInput::PrivateGameInput(const fs::path& file, RECT bounds) : state_(std::make_unique<State>()) {
    state_->bounds = bounds;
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

    state_->mapping.reset(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(PrivatePadState), nullptr));
    state_->ready.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (state_->mapping) {
        state_->pad = static_cast<PrivatePadState*>(MapViewOfFile(state_->mapping.get(), FILE_MAP_WRITE, 0, 0,
                                                                  sizeof(PrivatePadState)));
    }
    if (!state_->pad || !state_->ready) throw Error{L"게임 전용 입력 연결을 만들 수 없습니다."};
}

PrivateGameInput::~PrivateGameInput() = default;

const fs::path& PrivateGameInput::executable() const noexcept { return state_->executable; }

void PrivateGameInput::launch(PROCESS_INFORMATION& process) {
    const auto current = GetCurrentProcess();
    HANDLE read{}, notify{};
    if (!DuplicateHandle(current, state_->mapping.get(), current, &read, FILE_MAP_READ, TRUE, 0))
        throw Error{L"게임 전용 입력을 읽기 전용으로 연결할 수 없습니다."};
    const Handle mapping(read);
    if (!DuplicateHandle(current, state_->ready.get(), current, &notify, EVENT_MODIFY_STATE, TRUE, 0))
        throw Error{L"게임 전용 입력의 확인 신호를 준비할 수 없습니다."};
    const Handle ready(notify);
    HANDLE passed[]{read, notify};
    SIZE_T bytes{};
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    std::vector<std::byte> buffer(bytes);
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer.data());
    if (!InitializeProcThreadAttributeList(attributes, 1, 0, &bytes))
        throw Error{L"게임 전용 프로세스의 실행 옵션을 준비할 수 없습니다."};
    struct ReleaseAttributes {
        LPPROC_THREAD_ATTRIBUTE_LIST list;
        ~ReleaseAttributes() { DeleteProcThreadAttributeList(list); }
    } release{attributes};
    if (!UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, passed, sizeof(passed), nullptr, nullptr))
        throw Error{L"게임 프로세스에 전용 입력 연결을 전달할 수 없습니다."};
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.lpAttributeList = attributes;
    const auto rect = state_->bounds;
    const LONG width = rect.right - rect.left;
    const LONG height = rect.bottom - rect.top;
    startup.StartupInfo.dwFlags = STARTF_USEPOSITION | STARTF_USESIZE;
    startup.StartupInfo.dwX = static_cast<DWORD>(rect.left);
    startup.StartupInfo.dwY = static_cast<DWORD>(rect.top);
    startup.StartupInfo.dwXSize = static_cast<DWORD>(width);
    startup.StartupInfo.dwYSize = static_cast<DWORD>(height);
    auto environment = game_environment(mapping.get(), ready.get());
    auto command = L"\"" + executable().native() + L"\"";
    if (name_is(executable(), L"ff7remake_.exe")) {
        command += L" -WINDOWED -ForceRes -ResX=" + std::to_wstring(width) + L" -ResY=" + std::to_wstring(height) +
                   L" -WinX=" + std::to_wstring(rect.left) + L" -WinY=" + std::to_wstring(rect.top);
    }
    if (!CreateProcessW(executable().c_str(), command.data(), nullptr, nullptr, TRUE,
                        CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT,
                        environment.data(), executable().parent_path().c_str(), &startup.StartupInfo, &process))
        throw Error{L"등록된 게임을 전용 입력 모드로 실행할 수 없습니다."};
}

void PrivateGameInput::wait_until_ready(HANDLE process) const {
    HANDLE waits[]{state_->ready.get(), process};
    if (WaitForMultipleObjects(static_cast<DWORD>(std::size(waits)), waits, FALSE, 15'000) != WAIT_OBJECT_0)
        throw Error{L"이 실행 파일에서 전용 입력을 확인하지 못했습니다. XInput 1.3을 사용하는 실제 게임 실행 파일을 등록하세요."};
}

void PrivateGameInput::report(const GamepadReport& state) noexcept {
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

} // namespace fw3::transfer::remote
