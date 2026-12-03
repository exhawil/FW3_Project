#include "inventory.hpp"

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

} // namespace sysinfo

