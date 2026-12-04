#include "inventory.hpp"
#include "start_menu.hpp"

#include <shlobj.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>

namespace sysinfo {
namespace {

using Microsoft::WRL::ComPtr;
constexpr wchar_t run_key[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t once_key[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce";
constexpr wchar_t approval_root[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\";

struct Location {
    HKEY root;
    const wchar_t* key;
    REGSAM view;
    bool once;
};

Location run_location(Source source) {
    switch (source) {
    case Source::run_user: return {HKEY_CURRENT_USER, run_key, 0, false};
    case Source::once_user: return {HKEY_CURRENT_USER, once_key, 0, true};
    case Source::run_machine: return {HKEY_LOCAL_MACHINE, run_key, KEY_WOW64_64KEY, false};
    case Source::once_machine: return {HKEY_LOCAL_MACHINE, once_key, KEY_WOW64_64KEY, true};
    case Source::run_machine32: return {HKEY_LOCAL_MACHINE, run_key, KEY_WOW64_32KEY, false};
    case Source::once_machine32: return {HKEY_LOCAL_MACHINE, once_key, KEY_WOW64_32KEY, true};
    default: fail(L"Invalid Run registry source.");
    }
}

class Key {
public:
    Key(const Location& location, REGSAM rights, bool create = false) {
        const auto status = create
            ? RegCreateKeyExW(location.root, location.key, 0, nullptr, 0, rights | location.view,
                              nullptr, &key_, nullptr)
            : RegOpenKeyExW(location.root, location.key, 0, rights | location.view, &key_);
        if (status != ERROR_SUCCESS && (create || !absent(status)))
            win_fail(L"Open registry key " + Text(location.key), status);
    }
    ~Key() { if (key_) RegCloseKey(key_); }
    Key(const Key&) = delete;
    Key& operator=(const Key&) = delete;
    HKEY get() const { return key_; }
private:
    HKEY key_ = nullptr;
};

std::optional<Snapshot> read_registry(HKEY key, const Text& name) {
    if (!key) return {};
    for (int attempt = 0; attempt < 4; ++attempt) {
        DWORD type = 0;
        DWORD size = 0;
        auto status = RegQueryValueExW(key, name.c_str(), nullptr, &type, nullptr, &size);
        if (absent(status)) return {};
        if (status != ERROR_SUCCESS) win_fail(L"Read registry value " + name, status);
        if (size > 1024 * 1024) fail(L"Registry value exceeds 1 MiB.", ERROR_FILE_TOO_LARGE);
        std::vector<BYTE> data(std::max<DWORD>(size, 1));
        status = RegQueryValueExW(key, name.c_str(), nullptr, &type, data.data(), &size);
        if (absent(status)) return {};
        if (status == ERROR_MORE_DATA) continue;
        if (status != ERROR_SUCCESS) win_fail(L"Read registry value " + name, status);
        return Snapshot{{number(type), pack_bytes(data.data(), size)}};
    }
    fail(L"Registry value changed while reading.", ERROR_RETRY);
}

std::optional<Snapshot> read_run(const Id& id, Action) {
    const Key key(run_location(id.source), KEY_QUERY_VALUE);
    return read_registry(key.get(), id.name);
}

Text command_of(const Snapshot& value) {
    const auto type = to_number(value.fields.at(0));
    if (type != REG_SZ && type != REG_EXPAND_SZ) return {};
    const auto data = unpack_bytes(value.fields.at(1));
    if (data.empty() || data.size() % sizeof(wchar_t)) return {};
    Text command(data.size() / sizeof(wchar_t), L'\0');
    memcpy(command.data(), data.data(), data.size());
    while (!command.empty() && command.back() == L'\0') command.pop_back();
    return command.find(L'\0') == Text::npos ? command : Text{};
}

Text approval(HKEY root, const wchar_t* group, const Text& name, const wchar_t* fallback) {
    const Text location = Text(approval_root) + group;
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, location.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS)
        return fallback;
    std::array<BYTE, 12> bytes{};
    DWORD size = static_cast<DWORD>(bytes.size());
    DWORD type = 0;
    const auto result = RegQueryValueExW(key, name.c_str(), nullptr, &type, bytes.data(), &size);
    RegCloseKey(key);
    if (result == ERROR_SUCCESS && type == REG_BINARY && size == bytes.size() &&
        bytes[1] == 0 && bytes[2] == 0 && bytes[3] == 0) {
        if (bytes[0] == 2) return L"enabled";
        if (bytes[0] == 3) return L"disabled";
    }
    return fallback;
}

Entry run_entry(const Id& id, const Snapshot& value) {
    const auto location = run_location(id.source);
    auto command = command_of(value);
    auto target = check_command(command);
    if (location.root == HKEY_LOCAL_MACHINE && command.find(L'%') != Text::npos &&
        target.health == Health::missing) target.health = Health::unknown;
    auto state = location.once ? Text(L"one-time") :
        approval(location.root, id.source == Source::run_machine32 ? L"Run32" : L"Run", id.name, L"registered");
    return {id, id.name, std::move(command), location.once ? L"logon once" : L"logon",
            std::move(state), std::move(target)};
}

Entry inspect_run(const Id& id) {
    const auto value = read_run(id, Action::command);
    if (!value) fail(L"Run value does not exist.", ERROR_NOT_FOUND);
    return run_entry(id, *value);
}

void list_run(Source source, Inventory& inventory) {
    const Key key(run_location(source), KEY_QUERY_VALUE);
    if (!key.get()) return;
    Text name(16384, L'\0');
    for (DWORD index = 0;; ++index) {
        DWORD length = static_cast<DWORD>(name.size());
        const auto status = RegEnumValueW(key.get(), index, name.data(), &length, nullptr, nullptr, nullptr, nullptr);
        if (status == ERROR_NO_MORE_ITEMS) break;
        if (status != ERROR_SUCCESS) win_fail(L"Enumerate Run registry values", status);
        if (!length) continue;
        const Id id{source, Text(name.data(), length)};
        try {
            if (const auto value = read_registry(key.get(), id.name))
                inventory.entries.push_back(run_entry(id, *value));
        } catch (const Failure& error) {
            inventory.warnings.push_back(id_text(id) + L": " + error.message);
        }
    }
}

std::optional<Snapshot> prepare_run(const Id&, Action action, View value,
                                    const Snapshot& before, const fs::path&) {
    if (action == Action::remove || action == Action::stop) return {};
    const auto type = to_number(before.fields.at(0));
    if (action != Action::command || (type != REG_SZ && type != REG_EXPAND_SZ) ||
        value.find_first_not_of(L" \t") == View::npos ||
        value.size() > 260 || value.find(L'\0') != View::npos)
        fail(L"A Run string requires --command with 1 to 260 characters.", ERROR_INVALID_PARAMETER);
    const Text replacement(value);
    return Snapshot{{before.fields[0],
                     pack_bytes(replacement.c_str(), (replacement.size() + 1) * sizeof(wchar_t))}};
}

void apply_run(const Id& id, Action, const std::optional<Snapshot>& value, const fs::path&, bool) {
    const Key key(run_location(id.source), KEY_SET_VALUE, value.has_value());
    if (!key.get()) fail(L"Run registry key no longer exists.", ERROR_NOT_FOUND);
    LSTATUS status;
    if (value) {
        const auto type = to_number(value->fields.at(0));
        const auto bytes = unpack_bytes(value->fields.at(1));
        status = RegSetValueExW(key.get(), id.name.c_str(), 0, type, bytes.data(), static_cast<DWORD>(bytes.size()));
    } else {
        status = RegDeleteValueW(key.get(), id.name.c_str());
    }
    if (status != ERROR_SUCCESS) win_fail(L"Update Run registry value", status);
}

fs::path startup_folder(Source source) {
    return known_folder(source == Source::startup_user ? FOLDERID_Startup : FOLDERID_CommonStartup);
}

fs::path startup_path(const Id& id) { return startup_folder(id.source) / id.name; }

ComPtr<IShellLinkW> load_link(const fs::path& path) {
    ComPtr<IShellLinkW> link;
    check_hresult(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&link)), L"Open Windows shortcut handler");
    ComPtr<IPersistFile> file;
    check_hresult(link.As(&file), L"Open shortcut file interface");
    check_hresult(file->Load(path.c_str(), STGM_READ), L"Load shortcut");
    return link;
}

bool advertised(IShellLinkW* link) {
    ComPtr<IShellLinkDataList> data;
    DWORD flags = 0;
    return SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&data))) &&
        SUCCEEDED(data->GetFlags(&flags)) && (flags & SLDF_HAS_DARWINID) != 0;
}

Entry startup_entry(const Id& id, const fs::path& path) {
    Entry entry{id, id.name, path.wstring(), L"logon",
        approval(id.source == Source::startup_user ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE,
                 L"StartupFolder", id.name, L"registered"), {}};
    if (!equal(path.extension().wstring(), L".lnk")) {
        entry.target = check_path(path.wstring());
        return entry;
    }
    // Read stored link data without resolving, updating or launching the shortcut.
    auto link = load_link(path);
    if (advertised(link.Get())) {
        entry.state += L" (MSI)";
        entry.target_editable = false;
        return entry;
    }
    Text target(32768, L'\0');
    Text arguments(32768, L'\0');
    const auto result = link->GetPath(target.data(), static_cast<int>(target.size()), nullptr, SLGP_RAWPATH);
    if (result == S_OK && target.front()) {
        target.resize(wcslen(target.c_str()));
        entry.target = check_path(target);
        if (id.source == Source::startup_common && target.find(L'%') != Text::npos &&
            entry.target.health == Health::missing) entry.target.health = Health::unknown;
        entry.command = L"\"" + target + L"\"";
        if (SUCCEEDED(link->GetArguments(arguments.data(), static_cast<int>(arguments.size()))) && arguments.front())
            entry.command += L" " + Text(arguments.c_str());
    }
    return entry;
}

Entry inspect_startup(const Id& id) {
    const auto path = startup_path(id);
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) win_fail(L"Open startup entry");
    if (attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        fail(L"Startup entry is not an ordinary file.", ERROR_INVALID_PARAMETER);
    Com com;
    return startup_entry(id, path);
}

void list_startup(Source source, Inventory& inventory) {
    const auto folder = startup_folder(source);
    WIN32_FIND_DATAW file{};
    const HANDLE search = FindFirstFileW((folder / L"*").c_str(), &file);
    if (search == INVALID_HANDLE_VALUE) {
        if (!absent(GetLastError())) win_fail(L"Enumerate Startup folder");
        return;
    }
    struct SearchGuard { HANDLE handle; ~SearchGuard() { FindClose(handle); } } guard{search};
    Com com;
    do {
        if ((file.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
            equal(file.cFileName, L"desktop.ini")) continue;
        const Id id{source, file.cFileName};
        try {
            inventory.entries.push_back(startup_entry(id, folder / file.cFileName));
        } catch (const Failure& error) {
            inventory.entries.push_back({id, id.name, (folder / file.cFileName).wstring(),
                                         L"logon", L"unreadable", {}});
            inventory.warnings.push_back(id_text(id) + L": " + error.message);
        }
    } while (FindNextFileW(search, &file));
    if (GetLastError() != ERROR_NO_MORE_FILES) win_fail(L"Enumerate Startup folder");
}

std::optional<Snapshot> read_startup(const Id& id, Action) {
    try {
        return Snapshot{{read_bytes(startup_path(id))}};
    } catch (const Failure& error) {
        if (absent(error.code)) return {};
        throw;
    }
}

std::optional<Snapshot> prepare_startup(const Id& id, Action action, View value,
                                        const Snapshot& before, const fs::path& base) {
    const auto path = startup_path(id);
    if (equal(id.name, L"desktop.ini")) fail(L"This file is Startup folder metadata.", ERROR_NOT_SUPPORTED);
    if (action == Action::remove || action == Action::stop) {
        return {};
    }
    if (!equal(path.extension().wstring(), L".lnk"))
        fail(L"Only Windows .lnk shortcuts can be retargeted.", ERROR_NOT_SUPPORTED);
    const Text target = absolute_target(value);
    auto temp = base;
    temp += L".new.lnk";
    write_new(temp, before.fields.at(0));
    struct Cleanup { fs::path path; ~Cleanup() { DeleteFileW(path.c_str()); } } cleanup{temp};
    Com com;
    auto link = load_link(temp);
    if (advertised(link.Get())) fail(L"Windows Installer shortcuts retain an installer-managed target.", ERROR_NOT_SUPPORTED);
    check_hresult(link->SetPath(target.c_str()), L"Update shortcut target");
    ComPtr<IPersistFile> file;
    check_hresult(link.As(&file), L"Open shortcut file interface");
    check_hresult(file->Save(temp.c_str(), TRUE), L"Save updated shortcut");
    return Snapshot{{read_bytes(temp)}};
}

fs::path startup_stage(const fs::path& folder) {
    GUID id{};
    check_hresult(CoCreateGuid(&id), L"Name a Startup staging file");
    wchar_t name[39]{};
    if (!StringFromGUID2(id, name, static_cast<int>(std::size(name)))) fail(L"Name a Startup staging file.");
    return folder / (Text(name) + L".tmp");
}

void apply_startup(const Id& id, Action action, const std::optional<Snapshot>& value,
                   const fs::path& base, bool restoring) {
    const auto path = startup_path(id);
    if (action == Action::remove || action == Action::stop) {
        auto quarantine = base;
        quarantine += L".item";
        const auto& from = restoring ? quarantine : path;
        const auto& to = restoring ? path : quarantine;
        if (restoring && read_bytes(from) != value->fields.at(0))
            fail(L"The quarantined startup file has changed.", ERROR_REVISION_MISMATCH);
        if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH)) return;
        const auto move_error = GetLastError();
        if (move_error != ERROR_NOT_SAME_DEVICE)
            win_fail(L"Move file between Startup and backup storage", move_error);

        const auto temporary = startup_stage(to.parent_path());
        if (!CopyFileW(from.c_str(), temporary.c_str(), TRUE)) win_fail(L"Stage Startup file transfer");
        if (!MoveFileExW(temporary.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH)) {
            const auto error = GetLastError();
            DeleteFileW(temporary.c_str());
            win_fail(L"Finish Startup file transfer", error);
        }
        if (!DeleteFileW(from.c_str())) {
            const auto error = GetLastError();
            DeleteFileW(to.c_str());
            win_fail(L"Remove the source of the Startup file transfer", error);
        }
        return;
    }
    const auto temp = startup_stage(path.parent_path());
    write_new(temp, value->fields.at(0));
    if (!ReplaceFileW(path.c_str(), temp.c_str(), nullptr, 0, nullptr, nullptr)) {
        const DWORD error = GetLastError();
        DeleteFileW(temp.c_str());
        win_fail(L"Replace startup shortcut", error);
    }
}

} // namespace

const Provider registry_provider{list_run, inspect_run, read_run, prepare_run, apply_run};
const Provider startup_provider{list_startup, inspect_startup, read_startup, prepare_startup, apply_startup};

Text startup_registration_location(const Id& id) {
    switch (id.source) {
    case Source::startup_user:
    case Source::startup_common: return startup_path(id).native();
    case Source::service: return L"HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Services\\" + id.name;
    case Source::task: return id.name;
    default: {
        const auto registration = run_location(id.source);
        if (registration.root == HKEY_CURRENT_USER) return Text(L"HKEY_CURRENT_USER\\") + registration.key;
        if (registration.view == KEY_WOW64_32KEY) {
            constexpr View prefix = L"Software";
            return Text(L"HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node") +
                Text(View(registration.key).substr(prefix.size()));
        }
        return Text(L"HKEY_LOCAL_MACHINE\\") + registration.key;
    }
    }
}

namespace {

struct MenuRoot {
    fs::path path, startup;
    bool common;
};

bool menu_descendant(View path, View root) {
    return !root.empty() && path.size() > root.size() && path[root.size()] == L'\\' &&
           equal(path.substr(0, root.size()), root);
}

bool plain_local_directory(const fs::path& directory) {
    auto path = directory.root_path();
    const auto& root = path.native();
    if (root.size() != 3 || root[1] != L':' || root[2] != L'\\' ||
        GetDriveTypeW(path.c_str()) != DRIVE_FIXED) return false;
    for (const auto& part : directory.relative_path()) {
        if (part.empty() || part == L"." || part == L"..") return false;
        path /= part;
        const DWORD attributes = GetFileAttributesW((L"\\\\?\\" + path.wstring()).c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE))) return false;
    }
    return true;
}

MenuRoot start_menu_root(bool common) {
    const auto path = fs::path(known_folder(common ? FOLDERID_CommonStartMenu : FOLDERID_StartMenu)).lexically_normal();
    const auto startup = fs::path(known_folder(common ? FOLDERID_CommonStartup : FOLDERID_Startup)).lexically_normal();
    if (path == path.root_path()) fail(L"Start menu folder is unavailable.", ERROR_INVALID_DATA);
    return {path, startup, common};
}

bool in_start_menu(const fs::path& path, const MenuRoot& root) {
    if (!menu_descendant(path.native(), root.path.native()) ||
        menu_descendant(path.native(), root.startup.native()) ||
        !equal(path.extension().native(), L".lnk") || path != path.lexically_normal()) return false;
    const fs::path relative(path.native().substr(root.path.native().size() + 1));
    return std::ranges::all_of(relative, [](const auto& part) {
        const auto& name = part.native();
        return !name.empty() && name.back() != L'.' && name.back() != L' ' &&
               name.find(L':') == Text::npos;
    });
}

Handle open_menu_shortcut(const fs::path& path, DWORD access) {
    const Text extended = L"\\\\?\\" + path.wstring();
    Handle file(CreateFileW(extended.c_str(), GENERIC_READ | access, FILE_SHARE_READ, nullptr,
                            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file) win_fail(L"Open Start menu shortcut");
    Text actual(extended.size() + 1, L'\0');
    const DWORD length = GetFinalPathNameByHandleW(file.get(), actual.data(), static_cast<DWORD>(actual.size()), 0);
    if (!length) win_fail(L"Verify Start menu shortcut path");
    if (length >= actual.size() || !equal(View(actual.data(), length), extended))
        fail(L"Start menu shortcut is reached through a redirected path.", ERROR_INVALID_DATA);
    return file;
}

Text missing_shortcut_target(std::span<const BYTE> bytes, bool common) {
    ComPtr<IStream> stream;
    check_hresult(CreateStreamOnHGlobal(nullptr, TRUE, &stream), L"Create shortcut input stream");
    check_hresult(stream->Write(bytes.data(), static_cast<ULONG>(bytes.size()), nullptr), L"Read shortcut bytes");
    check_hresult(stream->Seek({}, STREAM_SEEK_SET, nullptr), L"Rewind shortcut input stream");
    ComPtr<IShellLinkW> link;
    check_hresult(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)),
                  L"Open Windows shortcut handler");
    ComPtr<IPersistStream> reader;
    check_hresult(link.As(&reader), L"Read Windows shortcut stream");
    check_hresult(reader->Load(stream.Get()), L"Load Start menu shortcut");
    if (advertised(link.Get())) return {};
    Text target(32768, L'\0');
    if (link->GetPath(target.data(), static_cast<int>(target.size()), nullptr, SLGP_RAWPATH) != S_OK || !target.front())
        return {};
    target.resize(wcslen(target.c_str()));
    if (common && target.find(L'%') != Text::npos) return {};
    target = expand(target);
    return missing_local_path(fs::path(target)) ? std::move(target) : Text{};
}

std::optional<BrokenStartShortcut> inspect_menu_shortcut(const fs::path& path, HANDLE file, bool common,
                                                       std::vector<BYTE>& bytes) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file, &info)) win_fail(L"Inspect Start menu shortcut");
    if ((info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE)) ||
        !info.nFileSizeLow || info.nFileSizeHigh || info.nFileSizeLow > 1024 * 1024) return {};
    bytes.resize(info.nFileSizeLow);
    DWORD read = 0;
    if (!ReadFile(file, bytes.data(), info.nFileSizeLow, &read, nullptr)) win_fail(L"Read Start menu shortcut");
    if (read != info.nFileSizeLow) fail(L"Start menu shortcut changed while reading.", ERROR_RETRY);
    auto target = missing_shortcut_target(bytes, common);
    if (target.empty()) return {};
    return BrokenStartShortcut{path, std::move(target), common, info.dwVolumeSerialNumber,
        (static_cast<ULONGLONG>(info.nFileIndexHigh) << 32) | info.nFileIndexLow,
        filetime_value(info.ftLastWriteTime), info.nFileSizeLow};
}

void scan_menu_root(const MenuRoot& root, StartMenuScan& result, std::stop_token cancellation) {
    std::vector<fs::path> pending{root.path};
    std::vector<BYTE> bytes;
    while (!pending.empty()) {
        auto path = std::move(pending.back());
        pending.pop_back();
        if (!plain_local_directory(path)) {
            result.warnings.push_back(path.wstring() + L": Cannot inspect the local Start menu directory.");
            continue;
        }
        WIN32_FIND_DATAW data{};
        const HANDLE search = FindFirstFileW((L"\\\\?\\" + (path / L"*").wstring()).c_str(), &data);
        if (search == INVALID_HANDLE_VALUE) {
            const DWORD code = GetLastError();
            if (!absent(code)) result.warnings.push_back(path.wstring() + L": " + number(code));
            continue;
        }
        struct SearchGuard { HANDLE handle; ~SearchGuard() { FindClose(handle); } } guard{search};
        do {
            if (cancellation.stop_requested()) fail(L"Start menu scan cancelled.", ERROR_CANCELLED);
            const View name(data.cFileName);
            if (name == L"." || name == L".." ||
                (data.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE))) continue;
            auto child = path / name;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (!equal(child.native(), root.startup.native())) pending.push_back(std::move(child));
            } else if (in_start_menu(child, root)) {
                try {
                    const auto file = open_menu_shortcut(child, 0);
                    if (auto entry = inspect_menu_shortcut(child, file.get(), root.common, bytes))
                        result.entries.push_back(std::move(*entry));
                } catch (const Failure& error) {
                    if (!absent(error.code)) result.warnings.push_back(child.wstring() + L": " + error.message);
                }
            }
        } while (FindNextFileW(search, &data));
        const DWORD code = GetLastError();
        if (code != ERROR_NO_MORE_FILES) result.warnings.push_back(path.wstring() + L": " + number(code));
    }
}

} // namespace

StartMenuScan scan_start_menu(std::stop_token cancellation) {
    StartMenuScan result;
    std::optional<MenuRoot> common;
    Com com;
    for (const bool shared : {true, false}) {
        if (cancellation.stop_requested()) fail(L"Start menu scan cancelled.", ERROR_CANCELLED);
        try {
            const auto root = start_menu_root(shared);
            if (!common || !equal(root.path.native(), common->path.native()))
                scan_menu_root(root, result, cancellation);
            if (shared) common = root;
        } catch (const Failure& error) {
            if (error.code == ERROR_CANCELLED) throw;
            result.warnings.push_back(Text(shared ? L"All users: " : L"Current user: ") + error.message);
        }
    }
    std::ranges::sort(result.entries, [](const auto& left, const auto& right) {
        return OrdinalLess{}(left.path.native(), right.path.native());
    });
    return result;
}

CleanupResult clean_start_menu(std::span<const BrokenStartShortcut> selection) {
    CleanupResult result;
    if (selection.empty()) return result;
    Com com;
    struct Pending {
        const BrokenStartShortcut& entry;
        Handle file;
    };
    std::vector<Pending> pending;
    std::vector<StartShortcutBackup> backup;
    std::vector<BYTE> bytes;
    std::array<std::optional<MenuRoot>, 2> roots;
    for (const auto& entry : selection) {
        try {
            auto& root = roots[entry.common];
            if (!root) root = start_menu_root(entry.common);
            if (!in_start_menu(entry.path, *root) || !plain_local_directory(entry.path.parent_path()))
                fail(L"The shortcut is outside the supported Start menu folders.", ERROR_INVALID_DATA);
            auto file = open_menu_shortcut(entry.path, DELETE);
            const auto current = inspect_menu_shortcut(entry.path, file.get(), entry.common, bytes);
            if (!current || !equal(current->target, entry.target) || current->volume != entry.volume ||
                current->file_id != entry.file_id || current->modified != entry.modified || current->size != entry.size)
                fail(L"The shortcut or its target changed since the scan.", ERROR_RETRY);
            const auto relative = entry.path.native().substr(root->path.native().size() + 1);
            backup.push_back({fs::path(entry.common ? L"AllUsers" : L"CurrentUser") / relative,
                              pack_bytes(bytes.data(), bytes.size())});
            pending.push_back({entry, std::move(file)});
        } catch (const Failure& error) {
            result.errors.push_back(entry.path.wstring() + L": " + error.message);
        }
    }
    if (pending.empty()) return result;
    result.backup = save_start_menu_backup(backup);
    for (auto& [entry, file] : pending) {
        try {
            if (!missing_local_path(fs::path(entry.target)))
                fail(L"The shortcut target changed during the backup.", ERROR_RETRY);
            FILE_DISPOSITION_INFO deletion{TRUE};
            if (!SetFileInformationByHandle(file.get(), FileDispositionInfo, &deletion, sizeof(deletion)))
                win_fail(L"Delete Start menu shortcut");
            file = Handle{};
            ++result.changed;
            SHChangeNotify(SHCNE_DELETE, SHCNF_PATHW, entry.path.c_str(), nullptr);
        } catch (const Failure& error) {
            result.errors.push_back(entry.path.wstring() + L": " + error.message);
        }
    }
    return result;
}

} // namespace sysinfo

