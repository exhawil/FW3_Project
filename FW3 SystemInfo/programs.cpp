#include "programs.hpp"
#include "shell_extensions.hpp"
#include "install_events.hpp"


#include <msi.h>
#include <msiquery.h>
#include <shellapi.h>
#undef ShellExecute
#include <shlobj.h>

#include <shldisp.h>
#include <exdisp.h>
#include <shlguid.h>
#include <wrl/client.h>
#include <algorithm>
#include <cwctype>
#include <sddl.h>
#include <ktmw32.h>
#include <iomanip>
#include <sstream>
#include <set>
#include <map>
#include <memory>
#include "Fw3Data.hpp"

namespace sysinfo {
namespace {

constexpr wchar_t uninstall_key[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
constexpr wchar_t app_paths[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths";
constexpr ProgramScope scopes[]{ProgramScope::user, ProgramScope::machine64, ProgramScope::machine32};

struct Location { HKEY root; REGSAM view; const wchar_t* label; };

Location location(ProgramScope scope) {
    switch (scope) {
    case ProgramScope::user: return {HKEY_CURRENT_USER, 0, L"HKCU"};
    case ProgramScope::machine64: return {HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY, L"HKLM (64-bit)"};
    case ProgramScope::machine32: return {HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY, L"HKLM (32-bit)"};
    }
    fail(L"Invalid program scope.");
}

class RegKey {
public:
    RegKey(HKEY root, const wchar_t* path, REGSAM access, DWORD options = 0) {
        const auto error = RegOpenKeyExW(root, path, options, access, &key_);
        if (error != ERROR_SUCCESS && !absent(error)) win_fail(L"Open registry key", error);
    }
    ~RegKey() { if (key_) RegCloseKey(key_); }
    RegKey(const RegKey&) = delete;
    RegKey& operator=(const RegKey&) = delete;
    HKEY get() const { return key_; }
private:
    HKEY key_{};
};

Text string_value(HKEY key, const wchar_t* name) {
    constexpr DWORD flags = RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ;
    DWORD bytes = 0;
    if (RegGetValueW(key, nullptr, name, flags, nullptr, nullptr, &bytes) != ERROR_SUCCESS ||
        bytes < sizeof(wchar_t) || bytes > 65536) return {};
    Text value(bytes / sizeof(wchar_t), L'\0');
    if (RegGetValueW(key, nullptr, name, flags, nullptr, value.data(), &bytes) != ERROR_SUCCESS) return {};
    value.resize(wcslen(value.c_str()));
    return value;
}

std::optional<DWORD> dword_value(HKEY key, const wchar_t* name) {
    DWORD data = 0, bytes = sizeof data;
    if (RegGetValueW(key, nullptr, name, RRF_RT_REG_DWORD, nullptr, &data, &bytes) == ERROR_SUCCESS) return data;
    return {};
}

template<class Callback>
void subkeys(ProgramScope scope, const wchar_t* path, Callback callback) {
    const auto where = location(scope);
    const RegKey parent(where.root, path, KEY_READ | where.view);
    if (!parent.get()) return;
    wchar_t name[256]{};
    for (DWORD index = 0;; ++index) {
        DWORD size = static_cast<DWORD>(std::size(name));
        const auto error = RegEnumKeyExW(parent.get(), index, name, &size, nullptr, nullptr, nullptr, nullptr);
        if (error == ERROR_NO_MORE_ITEMS) break;
        if (error != ERROR_SUCCESS) win_fail(L"Enumerate program registry keys", error);
        callback(parent.get(), Text(name, size));
    }
}

bool product_code(const Text& key) {
    if (key.size() != 38 || key.front() != L'{' || key.back() != L'}') return false;
    GUID parsed{};
    return SUCCEEDED(CLSIDFromString(key.c_str(), &parsed));
}

std::optional<Program> read_program(ProgramScope scope, Text name, HKEY key) {
    if (!key || dword_value(key, L"SystemComponent") == 1u || !string_value(key, L"ParentKeyName").empty()) return {};
    auto title = string_value(key, L"DisplayName");
    if (title.empty()) return {};
    Program program{scope, std::move(name), std::move(title), string_value(key, L"DisplayVersion"),
                    string_value(key, L"Publisher"), string_value(key, L"InstallDate"),
                    string_value(key, L"InstallLocation"), string_value(key, L"DisplayIcon"),
                    string_value(key, L"UninstallString")};
    if (const auto size = dword_value(key, L"EstimatedSize"))
        program.estimated_bytes = static_cast<ULONGLONG>(*size) * 1024;
    program.msi = dword_value(key, L"WindowsInstaller") == 1u && product_code(program.key);
    program.removable = dword_value(key, L"NoRemove") != 1u && (program.msi || !program.uninstall.empty());
    return program;
}

bool inside(View path, View root) {
    return !root.empty() && (equal(path, root) ||
        (path.size() > root.size() && path[root.size()] == L'\\' && equal(path.substr(0, root.size()), root)));
}

fs::path local_path(View value) {
    Text path = expand(path_argument(value));
    std::replace(path.begin(), path.end(), L'/', L'\\');
    if (path.size() < 4 || path[1] != L':' || path[2] != L'\\' ||
        path.find_first_of(L"\"%*?<>|") != Text::npos || path.find(L':', 2) != Text::npos ||
        GetDriveTypeW(path.substr(0, 3).c_str()) != DRIVE_FIXED) return {};
    return fs::path(path).lexically_normal();
}

bool has_reparse_ancestor(fs::path path) {
    while (!path.empty()) {
        const auto flags = GetFileAttributesW((L"\\\\?\\" + path.wstring()).c_str());
        if (flags == INVALID_FILE_ATTRIBUTES || (flags & FILE_ATTRIBUTE_REPARSE_POINT)) return true;
        const auto parent = path.parent_path();
        if (parent == path) break;
        path = parent;
    }
    return false;
}

fs::path scan_root(View value) {
    auto root = local_path(value);
    if (root.empty()) return {};
    if (root.filename().empty()) root = root.parent_path();
    if (root == root.root_path()) return {};
    for (const auto* folder : {&FOLDERID_Windows, &FOLDERID_System, &FOLDERID_SystemX86, &FOLDERID_ProgramFiles,
             &FOLDERID_ProgramFilesX86, &FOLDERID_ProgramFilesCommon, &FOLDERID_ProgramFilesCommonX86,
             &FOLDERID_Profile, &FOLDERID_LocalAppData, &FOLDERID_RoamingAppData, &FOLDERID_ProgramData}) {
        try {
            const fs::path common(known_folder(*folder));
            if (equal(root.wstring(), common.wstring()) || inside(common.wstring(), root.wstring())) return {};
        } catch (const Failure&) {}
    }
    if (has_reparse_ancestor(root)) return {};
    const auto flags = GetFileAttributesW(root.c_str());
    return flags != INVALID_FILE_ATTRIBUTES && (flags & FILE_ATTRIBUTE_DIRECTORY) ? root : fs::path{};
}

constexpr size_t max_listed_files = 100000;

void add_file(ProgramScan& result, Text path, ULONGLONG bytes, const wchar_t* source, FILETIME last_write) {
    ++result.file_count;
    result.bytes += bytes;
    if (result.files.size() < max_listed_files)
        result.files.push_back({std::move(path), bytes, source,
            filetime_value(last_write)});
}

ULONGLONG length(DWORD high, DWORD low) {
    return (static_cast<ULONGLONG>(high) << 32) | low;
}

void check_cancelled(std::stop_token cancellation) {
    if (cancellation.stop_requested()) fail(L"The program scan was cancelled.", ERROR_CANCELLED);
}

void scan_tree(const fs::path& root, ProgramScan& result, std::stop_token cancellation,
               const wchar_t* source = L"install-location", size_t limit = SIZE_MAX) {
    std::vector<fs::path> pending{root};
    size_t unreadable = 0, links = 0;
    while (!pending.empty()) {
        check_cancelled(cancellation);
        auto directory = std::move(pending.back());
        pending.pop_back();
        // Do not follow junctions or symlinks, including directories replaced during iteration.
        if (has_reparse_ancestor(directory)) { ++links; continue; }
        WIN32_FIND_DATAW data{};
        const fs::path pattern = (L"\\\\?\\" + directory.wstring()) + L"\\*";
        const HANDLE search = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data,
                                               FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (search == INVALID_HANDLE_VALUE) {
            if (GetLastError() != ERROR_FILE_NOT_FOUND) ++unreadable;
            continue;
        }
        struct Search { HANDLE handle; ~Search() { FindClose(handle); } } guard{search};
        do {
            check_cancelled(cancellation);
            const View name(data.cFileName);
            if (name == L"." || name == L"..") continue;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) { ++links; continue; }
            auto child = directory / data.cFileName;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) pending.push_back(std::move(child));
            else {
                if (result.file_count >= limit) {
                    result.warnings.emplace_back(L"Detailed file search reached its candidate limit.");
                    return;
                }
                add_file(result, child.wstring(), length(data.nFileSizeHigh, data.nFileSizeLow), source, data.ftLastWriteTime);
            }
        } while (FindNextFileW(search, &data));
        if (GetLastError() != ERROR_NO_MORE_FILES) ++unreadable;
    }
    if (unreadable) result.warnings.push_back(L"Unreadable directories: " + std::to_wstring(unreadable));
    if (links) result.warnings.push_back(L"Links and junctions skipped: " + std::to_wstring(links));
}

class MsiHandle {
public:
    ~MsiHandle() { if (handle) MsiCloseHandle(handle); }
    MsiHandle() = default;
    MsiHandle(const MsiHandle&) = delete;
    MsiHandle& operator=(const MsiHandle&) = delete;
    MSIHANDLE handle{};
};

using References = std::map<Text, const wchar_t*, OrdinalLess>;
using RegistryReferences = std::map<Text, ProgramRegistry, OrdinalLess>;

void read_msi_file_table(MSIHANDLE database, const std::map<Text, fs::path>& component_folders,
                         References& files, std::stop_token cancellation) {
    if (component_folders.empty()) return;
    MsiHandle table;
    if (MsiDatabaseOpenViewW(database, L"SELECT `Component_`, `FileName` FROM `File`", &table.handle) == ERROR_SUCCESS &&
        MsiViewExecute(table.handle, 0) == ERROR_SUCCESS) {
        for (;;) {
            check_cancelled(cancellation);
            MsiHandle row;
            if (MsiViewFetch(table.handle, &row.handle) != ERROR_SUCCESS) break;
            wchar_t component[256]{}, filename[512]{};
            DWORD count = static_cast<DWORD>(std::size(component)), chars = static_cast<DWORD>(std::size(filename));
            if (MsiRecordGetStringW(row.handle, 1, component, &count) != ERROR_SUCCESS ||
                MsiRecordGetStringW(row.handle, 2, filename, &chars) != ERROR_SUCCESS) continue;
            const auto folder = component_folders.find(Text(component, count));
            if (folder == component_folders.end()) continue;
            const View variants(filename, chars);
            const auto separator = variants.find(L'|');
            const auto name = separator == View::npos ? variants : variants.substr(separator + 1);
            if (name.empty() || name == L"." || name == L".." || name.find_first_of(L"\\/:*?\"<>|") != View::npos)
                continue;
            auto file = folder->second / name;
            if (separator != View::npos && GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES) {
                const auto short_name = variants.substr(0, separator);
                if (!short_name.empty() && short_name != L"." && short_name != L".." &&
                    short_name.find_first_of(L"\\/:*?\"<>|") == View::npos) file = folder->second / short_name;
            }
            files.try_emplace(file.wstring(), L"msi-file-table");
        }
    }
}

void msi_links(const Program& program, References& files, RegistryReferences& registry, ProgramScan& scan,
               std::stop_token cancellation, bool detailed) {
    const HKEY roots[]{HKEY_CLASSES_ROOT, HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE, HKEY_USERS};
    constexpr const wchar_t* names[]{L"HKCR", L"HKCU", L"HKLM", L"HKU", L"HKPD"};
    MSIINSTALLCONTEXT context = MSIINSTALLCONTEXT_MACHINE;
    Text package(32768, L'\0');
    UINT status = ERROR_UNKNOWN_PRODUCT;
    for (const auto candidate : {MSIINSTALLCONTEXT_MACHINE, MSIINSTALLCONTEXT_USERUNMANAGED, MSIINSTALLCONTEXT_USERMANAGED}) {
        if ((candidate == MSIINSTALLCONTEXT_MACHINE) == (program.scope == ProgramScope::user)) continue;
        DWORD size = static_cast<DWORD>(package.size());
        status = MsiGetProductInfoExW(program.key.c_str(), nullptr, candidate, INSTALLPROPERTY_LOCALPACKAGE,
                                      package.data(), &size);
        if (status == ERROR_SUCCESS && size) {
            context = candidate;
            package.resize(size);
            break;
        }
        if (status == ERROR_SUCCESS) status = ERROR_FILE_NOT_FOUND;
    }
    const auto local = status == ERROR_SUCCESS ? local_path(package) : fs::path{};
    MsiHandle database, view;
    if (local.empty() || has_reparse_ancestor(local) ||
        MsiOpenDatabaseW(local.c_str(), MSIDBOPEN_READONLY, &database.handle) != ERROR_SUCCESS ||
        MsiDatabaseOpenViewW(database.handle, L"SELECT `ComponentId`, `Component`, `Attributes` FROM `Component`", &view.handle) != ERROR_SUCCESS ||
        MsiViewExecute(view.handle, 0) != ERROR_SUCCESS) {
        scan.warnings.emplace_back(L"The cached MSI component table is unavailable.");
        return;
    }
    Text path(32768, L'\0');
    std::map<Text, bool> installed;
    std::map<Text, fs::path> component_folders;
    for (;;) {
        check_cancelled(cancellation);
        MsiHandle row;
        const auto fetched = MsiViewFetch(view.handle, &row.handle);
        if (fetched == ERROR_NO_MORE_ITEMS) break;
        if (fetched != ERROR_SUCCESS) {
            scan.warnings.emplace_back(L"Some MSI component paths could not be read.");
            break;
        }
        wchar_t guid[39]{};
        DWORD guid_size = static_cast<DWORD>(std::size(guid));
        if (MsiRecordGetStringW(row.handle, 1, guid, &guid_size) != ERROR_SUCCESS || guid_size != 38) continue;
        DWORD size = static_cast<DWORD>(path.size());
        if (MsiGetComponentPathExW(program.key.c_str(), guid, nullptr, context, path.data(), &size) != INSTALLSTATE_LOCAL ||
            !size || size >= path.size()) continue;
        wchar_t component[256]{};
        DWORD component_size = static_cast<DWORD>(std::size(component));
        if (MsiRecordGetStringW(row.handle, 2, component, &component_size) == ERROR_SUCCESS)
            installed.emplace(Text(component, component_size), (MsiRecordGetInteger(row.handle, 3) & 256) != 0);
        const View key_path(path.data(), size);
        if (key_path.size() > 4 && (key_path[0] == L'0' || key_path[0] == L'2') &&
            key_path[1] >= L'0' && key_path[1] <= L'4' && key_path.substr(2, 2) == L":\\") {
            const auto root = key_path[1] - L'0';
            const bool wide = key_path[0] == L'2';
            const Text subkey(key_path.substr(4));
            auto label = Text(names[root]) + (wide ? L" (64-bit)\\" : L" (32-bit)\\") + subkey;
            std::optional<ProgramRegistryProbe> probe;
            const REGSAM registry_view = wide ? KEY_WOW64_64KEY : KEY_WOW64_32KEY;
            if (root < std::size(roots)) probe = ProgramRegistryProbe{roots[root], registry_view, subkey};
            registry.try_emplace(label, ProgramRegistry{label, L"msi-component", {}, std::move(probe)});
        } else if (const auto file = local_path(key_path); !file.empty()) {
            files.try_emplace(file.wstring(), L"msi-component");
            if (detailed && component_size && component_size < std::size(component)) {
                const auto attributes = GetFileAttributesW(file.c_str());
                if (attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT))
                    component_folders.try_emplace(Text(component, component_size),
                        attributes & FILE_ATTRIBUTE_DIRECTORY ? file : file.parent_path());
            }
        }
    }
    read_msi_file_table(database.handle, component_folders, files, cancellation);
    MsiHandle table;
    if (MsiDatabaseOpenViewW(database.handle,
            L"SELECT `Root`, `Key`, `Name`, `Component_` FROM `Registry`", &table.handle) != ERROR_SUCCESS ||
        MsiViewExecute(table.handle, 0) != ERROR_SUCCESS) return;
    Text key_path(16384, L'\0');
    for (;;) {
        check_cancelled(cancellation);
        MsiHandle row;
        if (MsiViewFetch(table.handle, &row.handle) != ERROR_SUCCESS) break;
        wchar_t component[256]{};
        DWORD count = static_cast<DWORD>(std::size(component));
        if (MsiRecordGetStringW(row.handle, 4, component, &count) != ERROR_SUCCESS) continue;
        const auto match = installed.find(component);
        if (match == installed.end()) continue;
        int root = MsiRecordGetInteger(row.handle, 1);
        if (root == -1) root = context == MSIINSTALLCONTEXT_MACHINE ? 2 : 1;
        if (root < 0 || root > 3) continue;
        count = static_cast<DWORD>(key_path.size());
        if (MsiRecordGetStringW(row.handle, 2, key_path.data(), &count) != ERROR_SUCCESS || !count) continue;
        const View key(key_path.data(), count);
        if (key.find(L'[') != View::npos) continue; // The cached MSI has no installation-time property values.
        try {
            const REGSAM view_flag = match->second ? KEY_WOW64_64KEY : KEY_WOW64_32KEY;
            const RegKey live(roots[root], key_path.c_str(), KEY_QUERY_VALUE | view_flag);
            if (!live.get()) continue;
            wchar_t value[1024]{};
            DWORD value_len = static_cast<DWORD>(std::size(value));
            Text label = Text(names[root]) + (match->second ? L" (64-bit)\\" : L" (32-bit)\\") + Text(key);
            ProgramRegistryProbe probe{roots[root], view_flag, Text(key)};
            if (MsiRecordGetStringW(row.handle, 3, value, &value_len) == ERROR_SUCCESS) {
                const View name(value, value_len);
                if (name != L"+" && name != L"-" && name != L"*" && name.find(L'[') == View::npos) {
                    DWORD bytes = 0;
                    if (RegQueryValueExW(live.get(), value, nullptr, nullptr, nullptr, &bytes) != ERROR_SUCCESS) continue;
                    probe.value = Text(name);
                    label += name.empty() ? L" → (Default)" : L" → " + Text(name);
                }
            }
            registry.try_emplace(label, ProgramRegistry{label, L"msi-registry-table", {}, std::move(probe)});
        } catch (const Failure&) {}
    }
}

Text icon_path(Text value) {
    const auto comma = value.find_last_of(L',');
    if (comma != Text::npos && comma + 1 < value.size() &&
        value.find_first_not_of(L" -0123456789", comma + 1) == Text::npos) value.resize(comma);
    return value;
}

struct Command { fs::path file; Text arguments; };

Command uninstall_command(View raw) {
    const auto start = raw.find_first_not_of(L" \t");
    if (start == View::npos) fail(L"The uninstaller command is empty.", ERROR_INVALID_DATA);
    raw.remove_prefix(start);
    size_t end = 0;
    Text executable;
    if (raw.front() == L'"') {
        end = raw.find(L'"', 1);
        if (end == View::npos || end == 1) fail(L"The uninstaller command has invalid quoting.", ERROR_INVALID_DATA);
        executable = raw.substr(1, end++ - 1);
        if (end < raw.size() && raw[end] != L' ' && raw[end] != L'\t')
            fail(L"The uninstaller command has invalid arguments.", ERROR_INVALID_DATA);
    } else {
        // Select a complete executable path before passing arguments to Windows.
        // A Program Files path may be registered without quotes.
        for (end = 0; end < raw.size(); ++end) {
            if (end + 4 > raw.size() || !equal(raw.substr(end, 4), L".exe")) continue;
            if (end + 4 < raw.size() && raw[end + 4] != L' ' && raw[end + 4] != L'\t') continue;
            end += 4;
            executable = raw.substr(0, end);
            break;
        }
        if (executable.empty()) fail(L"The registered uninstaller is not an executable command.", ERROR_NOT_SUPPORTED);
    }
    fs::path path;
    if (equal(executable, L"rundll32.exe") || equal(executable, L"msiexec.exe"))
        path = fs::path(known_folder(FOLDERID_System)) / executable;
    else
        path = local_path(executable);
    if (path.empty() || !equal(path.extension().wstring(), L".exe") || check_path(path.wstring()).health != Health::present)
        fail(L"The registered uninstall executable is unavailable.", ERROR_FILE_NOT_FOUND);
    const auto args = raw.find_first_not_of(L" \t", end);
    return {std::move(path), args == View::npos ? Text{} : Text(raw.substr(args))};
}

using Microsoft::WRL::ComPtr;

void verify_desktop_user(HWND desktop) {
    DWORD pid = 0;
    GetWindowThreadProcessId(desktop, &pid);
    const Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!process) win_fail(L"Open the interactive Windows desktop process");
    HANDLE desktop_raw = nullptr, own_raw = nullptr;
    if (!OpenProcessToken(process.get(), TOKEN_QUERY, &desktop_raw)) win_fail(L"Read Windows desktop token");
    const Handle desktop_token(desktop_raw);
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &own_raw)) win_fail(L"Read application token");
    const Handle own_token(own_raw);
    auto user = [](HANDLE token) {
        DWORD bytes = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &bytes);
        std::vector<BYTE> value(bytes);
        if (!GetTokenInformation(token, TokenUser, value.data(), bytes, &bytes)) win_fail(L"Read process user");
        return value;
    };
    const auto shell_user = user(desktop_token.get());
    const auto own_user = user(own_token.get());
    TOKEN_ELEVATION elevation{};
    DWORD bytes = 0;
    if (!GetTokenInformation(desktop_token.get(), TokenElevation, &elevation, sizeof(elevation), &bytes))
        win_fail(L"Read desktop elevation");
    if (elevation.TokenIsElevated ||
        !EqualSid(reinterpret_cast<const TOKEN_USER*>(shell_user.data())->User.Sid,
                  reinterpret_cast<const TOKEN_USER*>(own_user.data())->User.Sid))
        fail(L"The current user's standard Windows desktop is unavailable.", ERROR_ACCESS_DENIED);
}

struct VariantString {
    VARIANT value{};
    explicit VariantString(const wchar_t* text) {
        value.vt = VT_BSTR;
        value.bstrVal = SysAllocString(text);
        if (!value.bstrVal) fail(L"Allocate launch arguments.", ERROR_OUTOFMEMORY);
    }
    ~VariantString() { VariantClear(&value); }
    VariantString(const VariantString&) = delete;
    VariantString& operator=(const VariantString&) = delete;
};

void launch_from_desktop(const Command& command) {
    ComPtr<IShellWindows> windows;
    check_hresult(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&windows)),
                  L"Open Windows desktop automation");
    VARIANT desktop{}, empty{};
    desktop.vt = VT_I4;
    desktop.lVal = CSIDL_DESKTOP;
    long hwnd = 0;
    ComPtr<IDispatch> window;
    const auto found = windows->FindWindowSW(&desktop, &empty, SWC_DESKTOP, &hwnd, SWFO_NEEDDISPATCH, &window);
    check_hresult(found, L"Find the interactive Windows desktop");
    if (!window || !hwnd) fail(L"The interactive Windows desktop is unavailable.", ERROR_NOT_FOUND);
    verify_desktop_user(reinterpret_cast<HWND>(static_cast<INT_PTR>(hwnd)));
    ComPtr<IServiceProvider> provider;
    check_hresult(window.As(&provider), L"Open Windows desktop services");
    ComPtr<IShellBrowser> browser;
    check_hresult(provider->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser)), L"Open the desktop browser");
    ComPtr<IShellView> view;
    check_hresult(browser->QueryActiveShellView(&view), L"Open the desktop view");
    ComPtr<IDispatch> desktop_folder;
    check_hresult(view->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARGS(&desktop_folder)),
                  L"Get the desktop folder automation object");
    ComPtr<IShellFolderViewDual> folder;
    check_hresult(desktop_folder.As(&folder), L"Open the desktop folder automation interface");
    ComPtr<IDispatch> application;
    check_hresult(folder->get_Application(&application), L"Open desktop application automation");
    ComPtr<IShellDispatch2> shell;
    check_hresult(application.As(&shell), L"Open the desktop launcher");
    const VariantString file(command.file.c_str()), args(command.arguments.c_str()),
        directory(command.file.parent_path().c_str()), verb(L"open");
    VARIANT show{};
    show.vt = VT_I4;
    show.lVal = SW_SHOWNORMAL;
    check_hresult(shell->ShellExecute(file.value.bstrVal, args.value, directory.value, verb.value, show),
                  L"Start the uninstaller through Windows Explorer");
}

Handle launch(HWND owner, const Command& command, const fs::path& directory, bool standard_user = false) {
    Com com;
    if (standard_user && elevated()) {
        launch_from_desktop(command);
        return Handle{};
    }
    SHELLEXECUTEINFOW shell{};
    shell.cbSize = sizeof(shell);
    shell.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI | SEE_MASK_NOCLOSEPROCESS;
    shell.hwnd = owner;
    shell.lpVerb = L"open";
    shell.lpFile = command.file.c_str();
    shell.lpParameters = command.arguments.empty() ? nullptr : command.arguments.c_str();
    shell.lpDirectory = directory.c_str();
    shell.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&shell)) win_fail(L"Start installation or removal");
    return Handle(shell.hProcess);
}

fs::path msi_executable() { return fs::path(known_folder(FOLDERID_System)) / L"msiexec.exe"; }

struct RegistryReference {
    Text path;
    const wchar_t* source;
    std::vector<Text> targets;
    std::optional<ProgramRegistryKey> key;
    std::optional<ProgramRegistryProbe> probe;
};

struct RegistrySnapshot {
    std::vector<RegistryReference> references;
    std::vector<Text> warnings;
};

std::vector<Text> reference_targets(View value, bool command) {
    std::vector<Text> targets;
    const auto add = [&](View candidate) {
        auto target = local_path(candidate).wstring();
        if (!target.empty()) targets.push_back(std::move(target));
    };
    if (!command) {
        add(value);
        return targets;
    }
    const auto start = value.find_first_not_of(L" \t");
    if (start == View::npos) return targets;
    const auto first = value.substr(start);
    if (first.front() == L'"') {
        const auto end = first.find(L'"', 1);
        if (end != View::npos) add(first.substr(1, end - 1));
        return targets;
    }
    if (first.size() < 3 || (first[1] != L':' && first.front() != L'%')) return targets;
    for (size_t end = first.find_first_of(L" \t");; end = first.find_first_of(L" \t", end + 1)) {
        const auto candidate = first.substr(0, end);
        if (candidate.size() >= 4) {
            const auto extension = candidate.substr(candidate.size() - 4);
            if (equal(extension, L".exe") || equal(extension, L".dll") || equal(extension, L".com") ||
                equal(extension, L".cmd") || equal(extension, L".bat"))
                add(candidate);
        }
        if (end == View::npos) break;
    }
    return targets;
}

RegistrySnapshot read_registry_links(std::stop_token cancellation) {
    RegistrySnapshot snapshot;
    auto& warnings = snapshot.warnings;
    const auto add = [&](Text path, const wchar_t* source, const Text& value, bool command, ProgramRegistryProbe probe) {
        auto targets = reference_targets(value, command);
        if (!targets.empty()) {
            probe.expected = value;
            snapshot.references.push_back({std::move(path), source, std::move(targets), {}, std::move(probe)});
        }
    };
    for (const auto scope : scopes) {
        check_cancelled(cancellation);
        try {
            subkeys(scope, app_paths, [&](HKEY parent, const Text& name) {
                check_cancelled(cancellation);
                const auto where = location(scope);
                const RegKey key(parent, name.c_str(), KEY_QUERY_VALUE | where.view);
                if (!key.get()) return;
                auto targets = reference_targets(string_value(key.get(), nullptr), false);
                if (targets.empty()) return;
                const auto subkey = Text(app_paths) + L"\\" + name;
                auto path = Text(where.label) + L"\\" + subkey;
                ProgramRegistryKey reference{scope, subkey, targets.front()};
                snapshot.references.push_back({std::move(path), L"app-paths", std::move(targets), std::move(reference)});
            });
        } catch (const Failure& error) {
            if (error.code == ERROR_CANCELLED) throw;
            warnings.push_back(L"App Paths: " + error.message);
        }
    }
    constexpr wchar_t service_root[] = L"SYSTEM\\CurrentControlSet\\Services";
    constexpr const wchar_t* autorun_roots[]{
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
        L"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce"};
    try {
        subkeys(ProgramScope::machine64, service_root, [&](HKEY parent, const Text& name) {
            check_cancelled(cancellation);
            try {
                const RegKey service(parent, name.c_str(), KEY_QUERY_VALUE);
                if (!service.get()) return;
                const auto subkey = Text(service_root) + L"\\" + name;
                const Text path = Text(L"HKLM\\") + subkey;
                add(path + L" → ImagePath", L"service-reference", string_value(service.get(), L"ImagePath"), true,
                    {HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY, subkey, L"ImagePath"});
                const RegKey config(service.get(), L"Parameters", KEY_QUERY_VALUE);
                if (config.get()) add(path + L"\\Parameters → ServiceDll", L"service-reference",
                    string_value(config.get(), L"ServiceDll"), false,
                    {HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY, subkey + L"\\Parameters", L"ServiceDll"});
            } catch (const Failure&) {}
        });
    } catch (const Failure& e) {
        if (e.code == ERROR_CANCELLED) throw;
        warnings.push_back(L"Service registry: " + e.message);
    }
    for (const auto scope : scopes) {
        check_cancelled(cancellation);
        const auto where = location(scope);
        for (const auto* base : autorun_roots) {
            try {
                const RegKey key(where.root, base, KEY_QUERY_VALUE | where.view);
                if (!key.get()) continue;
                Text name(16384, L'\0');
                for (DWORD index = 0;; ++index) {
                    check_cancelled(cancellation);
                    DWORD size = static_cast<DWORD>(name.size());
                    const auto code = RegEnumValueW(key.get(), index, name.data(), &size, nullptr, nullptr, nullptr, nullptr);
                    if (code == ERROR_NO_MORE_ITEMS) break;
                    if (code != ERROR_SUCCESS) win_fail(L"Enumerate startup registry values", code);
                    const Text value(name.data(), size);
                    add(Text(where.label) + L"\\" + base + L" → " + value, L"startup-reference",
                        string_value(key.get(), value.c_str()), true, {where.root, where.view, base, value});
                }
            } catch (const Failure& e) {
                if (e.code == ERROR_CANCELLED) throw;
                warnings.push_back(L"Startup registry: " + e.message);
            }
        }
        for (const auto* base : {L"Software\\Classes", L"Software\\Classes\\Applications"}) {
            try {
                subkeys(scope, base, [&](HKEY parent, const Text& name) {
                    check_cancelled(cancellation);
                    if (name.starts_with(L".") || name.starts_with(L"{")) return;
                    const Text subkey = name + L"\\shell\\open\\command";
                    try {
                        const RegKey command(parent, subkey.c_str(), KEY_QUERY_VALUE | where.view);
                        const auto full = Text(base) + L"\\" + subkey;
                        if (command.get()) add(Text(where.label) + L"\\" + full, L"file-association",
                            string_value(command.get(), nullptr), true, {where.root, where.view, full, Text{}});
                    } catch (const Failure&) {}
                });
            } catch (const Failure& e) {
                if (e.code == ERROR_CANCELLED) throw;
                warnings.push_back(L"File associations: " + e.message);
            }
        }
        constexpr wchar_t com_root[] = L"Software\\Classes\\CLSID";
        try {
            subkeys(scope, com_root, [&](HKEY parent, const Text& name) {
                check_cancelled(cancellation);
                for (const auto* type : {L"InprocServer32", L"LocalServer32"}) {
                    const auto subkey = name + L"\\" + type;
                    try {
                        const RegKey command(parent, subkey.c_str(), KEY_QUERY_VALUE | where.view);
                        const auto full = Text(com_root) + L"\\" + subkey;
                        if (command.get()) add(Text(where.label) + L"\\" + full, L"com-server",
                            string_value(command.get(), nullptr), true, {where.root, where.view, full, Text{}});
                    } catch (const Failure&) {}
                }
            });
        } catch (const Failure& e) {
            if (e.code == ERROR_CANCELLED) throw;
            warnings.push_back(L"COM registry: " + e.message);
        }
    }
    return snapshot;
}

} // namespace

Text program_scope(ProgramScope scope) {
    switch (scope) {
    case ProgramScope::user: return L"user";
    case ProgramScope::machine64: return L"machine64";
    case ProgramScope::machine32: return L"machine32";
    }
    fail(L"Invalid program scope.");
}

Text program_id(const Program& program) { return program_scope(program.scope) + L":" + program.key; }

bool is_program_id(View id) {
    return id.starts_with(L"user:") || id.starts_with(L"machine64:") || id.starts_with(L"machine32:");
}

Text program_registry_path(const Program& program) {
    return Text(location(program.scope).label) + L"\\" + uninstall_key + L"\\" + program.key;
}

namespace {
bool has_install_trace(const Program& program);
}

ProgramList list_programs(bool include_traces) {
    ProgramList result;
    for (const auto scope : scopes) {
        try {
            subkeys(scope, uninstall_key, [&](HKEY parent, const Text& name) {
                try {
                    const RegKey key(parent, name.c_str(), KEY_READ | location(scope).view);
                    if (auto entry = read_program(scope, name, key.get())) {
                        if (include_traces) entry->traced = has_install_trace(*entry);
                        result.entries.push_back(std::move(*entry));
                    }
                } catch (const Failure& error) {
                    result.warnings.push_back(program_scope(scope) + L":" + name + L": " + error.message);
                }
            });
        } catch (const Failure& error) {
            result.warnings.push_back(program_scope(scope) + L": " + error.message);
        }
    }
    std::ranges::stable_sort(result.entries, [](const Program& a, const Program& b) { return OrdinalLess{}(a.name, b.name); });
    return result;
}

Program inspect_program(View id) {
    const auto separator = id.find(L':');
    if (separator != View::npos && separator + 1 < id.size()) {
        const View name = id.substr(separator + 1);
        if (name.find_first_of(L"\\/") == View::npos && name.find(L'\0') == View::npos) {
            for (const auto scope : scopes) {
                if (id.substr(0, separator) != program_scope(scope)) continue;
                const auto where = location(scope);
                const auto path = Text(uninstall_key) + L"\\" + Text(name);
                const RegKey key(where.root, path.c_str(), KEY_READ | where.view);
                if (auto result = read_program(scope, Text(name), key.get())) return std::move(*result);
                fail(L"The installed program is no longer registered.", ERROR_NOT_FOUND);
            }
        }
    }
    fail(L"Use a program ID from programs list.", ERROR_INVALID_PARAMETER);
}

namespace {

constexpr wchar_t trace_group[] = L"FW3 SystemInfo\\InstallTraces";
constexpr wchar_t trace_header[] = L"FW3 Install Trace 1";
constexpr DWORD trace_max_bytes = 32 * 1024 * 1024;
constexpr size_t trace_max_records = 40000;

const HKEY trace_roots[]{HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE, HKEY_CLASSES_ROOT, HKEY_USERS};

Text trace_name(const Program& program) {
    auto identity = program_id(program);
    CharUpperBuffW(identity.data(), static_cast<DWORD>(identity.size()));
    ULONGLONG hash = 14695981039346656037ull;
    for (const auto ch : identity) {
        hash ^= ch;
        hash *= 1099511628211ull;
    }
    wchar_t name[64]{};
    swprintf_s(name, L"Trace-%016llx", hash);
    return Text(name);
}

fs::path install_trace_path(const Program& program) {
    const auto folder = fw3::data::directory(trace_group);
    return folder.empty() ? fs::path{} : folder / (trace_name(program) + L".bin");
}

bool has_install_trace(const Program& program) {
    const auto path = install_trace_path(program);
    if (path.empty()) return false;
    const auto flags = GetFileAttributesW(path.c_str());
    return flags != INVALID_FILE_ATTRIBUTES && !(flags & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
}

struct TracedRegistry {
    Text path;
    ProgramRegistryProbe probe;
    bool created;
};

struct InstallTrace {
    std::vector<std::pair<Text, bool>> files;
    std::vector<TracedRegistry> registry;
};

void write_install_trace(const Program& program, const InstallTrace& trace) {
    std::wostringstream out;
    out << trace_header << L'\n' << std::quoted(program_id(program)) << L'\n';
    for (const auto& [path, created] : trace.files) out << L"f " << created << L' ' << std::quoted(path) << L'\n';
    for (const auto& entry : trace.registry) {
        const auto where = std::ranges::find(trace_roots, entry.probe.root);
        if (where == std::end(trace_roots)) continue;
        out << L"r " << entry.created << L' ' << (where - std::begin(trace_roots)) << L' ' << entry.probe.view << L' '
            << std::quoted(entry.path) << L' ' << std::quoted(entry.probe.subkey) << L' ' << entry.probe.value.has_value()
            << L' ' << std::quoted(entry.probe.value.value_or(Text{})) << L'\n';
    }
    const auto raw = std::move(out).str();
    const auto bytes = raw.size() * sizeof(wchar_t);
    if (bytes > trace_max_bytes) fail(L"The install trace is too large to save.", ERROR_FILE_TOO_LARGE);
    if (!fw3::data::write(trace_group, trace_name(program).c_str(), raw.data(), static_cast<DWORD>(bytes)))
        fail(L"Could not save the installation trace.", ERROR_WRITE_FAULT);
}

InstallTrace read_install_trace(const Program& program) {
    InstallTrace trace;
    const auto path = install_trace_path(program);
    if (path.empty()) return trace;
    Text raw;
    try { raw = read_bytes(path, trace_max_bytes); }
    catch (const Failure& error) {
        if (absent(error.code)) return trace;
        throw;
    }
    if (raw.front() != L'\0') fail(L"Invalid installation trace encoding.", ERROR_INVALID_DATA);
    raw.erase(0, 1);
    std::wistringstream in(std::move(raw));
    Text header, id;
    if (!std::getline(in, header) || header != trace_header ||
        !(in >> std::quoted(id)) || !equal(id, program_id(program)))
        fail(L"The saved installation trace has a different program identity.", ERROR_INVALID_DATA);
    while (in >> std::ws && !in.eof()) {
        wchar_t kind{};
        bool created{};
        if (!(in >> kind >> created) || trace.files.size() + trace.registry.size() >= trace_max_records)
            fail(L"Invalid installation trace item.", ERROR_INVALID_DATA);
        if (kind == L'f') {
            Text file;
            if (!(in >> std::quoted(file)) || file.find(L'\0') != Text::npos)
                fail(L"Invalid installation trace file.", ERROR_INVALID_DATA);
            trace.files.emplace_back(std::move(file), created);
        } else if (kind == L'r') {
            size_t root{};
            REGSAM view{};
            Text label, key, value;
            bool has_value{};
            if (!(in >> root >> view >> std::quoted(label) >> std::quoted(key) >> has_value >> std::quoted(value)) ||
                root >= std::size(trace_roots) || (view && view != KEY_WOW64_32KEY && view != KEY_WOW64_64KEY) ||
                key.empty() || label.find(L'\0') != Text::npos || key.find(L'\0') != Text::npos || value.find(L'\0') != Text::npos)
                fail(L"Invalid installation trace registry entry.", ERROR_INVALID_DATA);
            trace.registry.push_back({std::move(label), {trace_roots[root], view, std::move(key),
                has_value ? std::optional(std::move(value)) : std::nullopt}, created});
        } else {
            fail(L"Unknown installation trace item.", ERROR_INVALID_DATA);
        }
    }
    return trace;
}

bool registry_entry_exists(const ProgramRegistryProbe& probe) {
    const RegKey key(probe.root, probe.subkey.c_str(), KEY_QUERY_VALUE | probe.view, REG_OPTION_OPEN_LINK);
    if (!key.get()) return false;
    if (probe.value) {
        const auto status = RegQueryValueExW(key.get(), probe.value->c_str(), nullptr, nullptr, nullptr, nullptr);
        if (absent(status)) return false;
        if (status != ERROR_SUCCESS) win_fail(L"Inspect installation trace registry value", status);
    }
    return true;
}

void merge_install_trace(const Program& program, ProgramScan& scan, References& files, RegistryReferences& registry,
                         std::stop_token cancellation) {
    const auto origin = [](bool created) { return created ? L"install-trace-created" : L"install-trace-modified"; };
    try {
        const auto trace = read_install_trace(program);
        for (const auto& [path, created] : trace.files) {
            check_cancelled(cancellation);
            const auto file = local_path(path);
            if (!file.empty() && equal(file.wstring(), path)) files.insert_or_assign(path, origin(created));
        }
        for (const auto& entry : trace.registry) {
            check_cancelled(cancellation);
            try {
                if (!registry_entry_exists(entry.probe)) continue;
                const auto registered = std::ranges::find_if(scan.registry, [&](const ProgramRegistry& row) {
                    return equal(row.path, entry.path);
                });
                if (registered != scan.registry.end()) continue;
                if (const auto existing = registry.find(entry.path); existing != registry.end())
                    existing->second.source = origin(entry.created);
                else registry.try_emplace(entry.path, ProgramRegistry{entry.path, origin(entry.created), {}, entry.probe});
            } catch (const Failure&) {}
        }
    } catch (const Failure& error) {
        if (error.code == ERROR_CANCELLED) throw;
        scan.warnings.push_back(error.message);
    }
}


struct RegistryWalk {
    size_t remaining = 100000;
    size_t skipped = 0;
    bool limited = false;
};

template<class Visit>
void walk_registry(HKEY parent, Text& path, REGSAM view, RegistryWalk& budget,
                   std::stop_token cancellation, const Visit& visit, unsigned depth = 0) {
    check_cancelled(cancellation);
    if (!budget.remaining || depth > 18) {
        budget.limited = true;
        return;
    }
    --budget.remaining;
    visit(parent, path);
    const auto prefix_size = path.size();
    const bool software_root = equal(path, L"SOFTWARE");
    wchar_t name[256]{};
    for (DWORD i = 0; budget.remaining; ++i) {
        DWORD count = static_cast<DWORD>(std::size(name));
        const auto status = RegEnumKeyExW(parent, i, name, &count, nullptr, nullptr, nullptr, nullptr);
        if (status == ERROR_NO_MORE_ITEMS) return;
        if (status != ERROR_SUCCESS) { ++budget.skipped; return; }
        if (software_root && (equal(name, L"Classes") || equal(name, L"Wow6432Node"))) continue;
        try {
            const RegKey child(parent, name, KEY_READ | view, REG_OPTION_OPEN_LINK);
            if (!child.get()) continue;
            path += L'\\';
            path.append(name, count);
            walk_registry(child.get(), path, view, budget, cancellation, visit, depth + 1);
        } catch (const Failure& error) {
            if (error.code == ERROR_CANCELLED) throw;
            ++budget.skipped;
        }
        path.resize(prefix_size);
    }
    budget.limited = true;
}

template<class Visit>
void walk_program_registry(const Location& where, RegistryWalk& budget, std::stop_token cancellation,
                           const Visit& visit) {
    // Windows exposes the current user's Classes hive through its own standard mount.
    for (const auto* path : {L"SOFTWARE\\Classes", L"SOFTWARE"}) {
        if (!budget.remaining) break;
        const RegKey key(where.root, path, KEY_READ | where.view);
        if (!key.get()) continue;
        RegistryWalk branch;
        Text subkey_path(path);
        walk_registry(key.get(), subkey_path, where.view, branch, cancellation, [&](HKEY opened, View subkey) {
            visit(opened, subkey);
            if (!budget.remaining) branch.remaining = 0;
        });
        budget.skipped += branch.skipped;
        budget.limited |= branch.limited;
    }
}

bool path_reference(View value, View path) {
    const auto boundary = [](wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' ||
        c == L'"' || c == L'\'' || c == L',' || c == L';' || c == L'=' || c == L'(' || c == L')' || c == L'[' || c == L']'; };
    if (path.empty() || value.size() < path.size()) return false;
    for (size_t start = 0; start + path.size() <= value.size();) {
        const int index = FindStringOrdinal(FIND_FROMSTART, value.data() + start,
            static_cast<int>(value.size() - start), path.data(), static_cast<int>(path.size()), TRUE);
        if (index < 0) return false;
        const auto first = start + static_cast<size_t>(index);
        const auto end = first + path.size();
        if ((!first || boundary(value[first - 1])) && (end == value.size() || value[end] == L'\\' ||
             value[end] == L'/' || boundary(value[end]))) return true;
        start = first + 1;
    }
    return false;
}

struct SearchEvidence {
    Text root, product;
    std::vector<Text> files;

    bool contains(View value) const {
        if (!product.empty() && path_reference(value, product)) return true;
        if (value.find_first_of(L"\\/%") == View::npos) return false;
        const auto match = [&](View path) {
            return path_reference(path, root) || std::ranges::any_of(files, [&](const auto& file) {
                return path_reference(path, file);
            });
        };
        if (match(value)) return true;
        if (value.find_first_of(L"/%") == View::npos) return false;
        auto normalized = value.find(L'%') == View::npos ? Text(value) : expand(value);
        std::replace(normalized.begin(), normalized.end(), L'/', L'\\');
        return normalized != value && match(normalized);
    }
};

void search_registry_detailed(const SearchEvidence& evidence, RegistryReferences& found,
                              std::set<Text, OrdinalLess>& related_folders, ProgramScan& scan,
                              std::stop_token cancellation) {
    if (evidence.root.empty() && evidence.files.empty() && evidence.product.empty()) return;
    constexpr size_t result_limit = 12000;
    constexpr wchar_t classes[] = L"SOFTWARE\\Classes\\";
    constexpr wchar_t registered[] = L"SOFTWARE\\RegisteredApplications";
    std::vector<wchar_t> name(16384), data(16384);
    for (const auto scope : scopes) {
        check_cancelled(cancellation);
        const auto where = location(scope);
        RegistryWalk budget;
        std::set<Text, OrdinalLess> identities, linked_keys, application_keys;
        struct Reference { Text subkey, value, target; };
        std::vector<Reference> links;
        const auto emit = [&](View subkey, std::optional<Text> value, const wchar_t* source, std::optional<Text> expected = {}) {
            if (found.size() >= result_limit) { budget.remaining = 0; return; }
            auto label = Text(where.label) + L"\\" + Text(subkey);
            if (value) label += L" → " + (value->empty() ? Text(L"(Default)") : *value);
            found.try_emplace(label, ProgramRegistry{label, source, {},
                ProgramRegistryProbe{where.root, where.view, Text(subkey), std::move(value), std::move(expected)}});
        };
        try {
            walk_program_registry(where, budget, cancellation, [&](HKEY key, View subkey) {
                if (!evidence.product.empty() && equal(subkey.substr(subkey.find_last_of(L'\\') + 1), evidence.product))
                    emit(subkey, {}, L"registry-product-code");
                if (std::ranges::any_of(application_keys, [&](const Text& parent) { return inside(subkey, parent); }))
                    emit(subkey, {}, L"registry-app-branch");
                bool anchored = false;
                for (DWORD i = 0; i < 2048 && budget.remaining; ++i) {
                    check_cancelled(cancellation);
                    DWORD chars = static_cast<DWORD>(name.size()), bytes = static_cast<DWORD>(data.size() * sizeof(wchar_t));
                    DWORD type = 0;
                    const auto status = RegEnumValueW(key, i, name.data(), &chars, nullptr, &type,
                                                       reinterpret_cast<BYTE*>(data.data()), &bytes);
                    if (status == ERROR_NO_MORE_ITEMS) break;
                    if (status == ERROR_MORE_DATA) continue;
                    if (status != ERROR_SUCCESS) { ++budget.skipped; break; }
                    const View label(name.data(), chars);
                    if (type == REG_NONE && !label.empty() && subkey.size() > std::size(classes) - 1 &&
                        equal(subkey.substr(0, std::size(classes) - 1), classes) &&
                        subkey[std::size(classes) - 1] == L'.' && subkey.ends_with(L"\\OpenWithProgids") && links.size() < result_limit)
                        links.push_back({Text(subkey), Text(label), Text(label)});
                    if (type != REG_SZ && type != REG_EXPAND_SZ && type != REG_MULTI_SZ) continue;
                    View raw(data.data(), bytes / sizeof(wchar_t));
                    bool matches = false;
                    while (!raw.empty()) {
                        const auto end = raw.find(L'\0');
                        const auto value = raw.substr(0, end);
                        if (evidence.contains(value)) matches = true;
                        if (end == View::npos) break;
                        raw.remove_prefix(end + 1);
                    }
                    if (matches) {
                        anchored = true;
                        emit(subkey, Text(label), L"registry-path-reference", type == REG_MULTI_SZ ? std::nullopt :
                            std::optional(string_value(key, name.data())));
                        if (std::ranges::count(subkey, L'\\') >= 2 && !inside(subkey, L"SOFTWARE\\Classes") &&
                            !inside(subkey, L"SOFTWARE\\Microsoft\\Windows") &&
                            (equal(label, L"InstallLocation") || equal(label, L"InstallDir") || equal(label, L"Executable")))
                            application_keys.emplace(subkey);
                        if (subkey.size() > std::size(classes) - 1 &&
                            equal(subkey.substr(0, std::size(classes) - 1), classes)) {
                            auto relative = subkey.substr(std::size(classes) - 1);
                            if (relative.size() > 6 && equal(relative.substr(0, 6), L"CLSID\\"))
                                relative.remove_prefix(6);
                            auto identity = relative.substr(0, relative.find(L'\\'));
                            if (!identity.empty() && identity.front() != L'.' && !equal(identity, L"Applications"))
                                identities.emplace(identity);
                        }
                        linked_keys.emplace(subkey);
                    }
                    if (type == REG_MULTI_SZ || links.size() >= result_limit) continue;
                    const View first(data.data(), bytes / sizeof(wchar_t));
                    const auto value = first.substr(0, first.find(L'\0'));
                    if (equal(subkey, registered)) {
                        if (!value.empty()) links.push_back({Text(subkey), Text(label), Text(value)});
                    } else if (subkey.size() > std::size(classes) - 1 && equal(subkey.substr(0, std::size(classes) - 1), classes)) {
                        const auto tail = subkey.substr(std::size(classes) - 1);
                        if (tail.starts_with(L".") && (label.empty() || tail.ends_with(L"\\OpenWithProgids"))) {
                            const auto target = label.empty() ? value : label;
                            if (!target.empty()) links.push_back({Text(subkey), Text(label), Text(target)});
                        } else if (value.size() == 38 && product_code(Text(value))) {
                            links.push_back({Text(subkey), Text(label), Text(value)});
                        }
                    }
                }
                if (anchored && related_folders.size() < 128) {
                    for (const auto* value_name : {L"DataDir", L"DataPath", L"CacheDir", L"CachePath", L"ConfigDir", L"ConfigPath",
                                             L"ProfileDir", L"ProfilePath", L"LogDir", L"LogPath"}) {
                        const auto folder = local_path(string_value(key, value_name));
                        if (!folder.empty()) related_folders.insert(folder.wstring());
                    }
                }
            });
            for (const auto& link : links) {
                check_cancelled(cancellation);
                if (identities.contains(link.target) || (equal(link.subkey, registered) &&
                    std::ranges::any_of(linked_keys, [&](const Text& key) { return inside(key, link.target); })))
                    emit(link.subkey, link.value, L"registry-linked-registration");
            }
        } catch (const Failure& error) {
            if (error.code == ERROR_CANCELLED) throw;
            scan.warnings.push_back(Text(where.label) + L": " + error.message);
        }
        if (budget.limited || found.size() >= result_limit)
            scan.warnings.push_back(Text(where.label) + L": Detailed registry search reached its traversal or result limit.");
        if (budget.skipped)
            scan.warnings.push_back(Text(where.label) + L": Unreadable registry keys or values: " + std::to_wstring(budget.skipped));
    }
}

Text normalized_product(View value) {
    Text result;
    for (const auto ch : value)
        if (iswalnum(ch)) result += static_cast<wchar_t>(towlower(ch));
    return result;
}

std::vector<fs::path> app_data_roots() {
    std::vector<fs::path> result;
    for (const auto* id : {&FOLDERID_LocalAppData, &FOLDERID_RoamingAppData, &FOLDERID_ProgramData,
                           &FOLDERID_ProgramFiles, &FOLDERID_ProgramFilesX86, &FOLDERID_UserProgramFiles}) {
        try {
            auto path = local_path(known_folder(*id));
            if (!path.empty() && !has_reparse_ancestor(path) &&
                std::ranges::none_of(result, [&](const auto& p) { return equal(p.wstring(), path.wstring()); }))
                result.push_back(std::move(path));
        } catch (const Failure&) {}
    }
    return result;
}

template<class Visitor>
void visit_directory(const fs::path& path, const Visitor& visit) {
    if (has_reparse_ancestor(path)) return;
    WIN32_FIND_DATAW item{};
    const HANDLE search = FindFirstFileExW((L"\\\\?\\" + path.wstring() + L"\\*").c_str(), FindExInfoBasic, &item,
                                          FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (search == INVALID_HANDLE_VALUE) return;
    struct Search { HANDLE handle; ~Search() { FindClose(handle); } } guard{search};
    do {
        const View name(item.cFileName);
        if (name != L"." && name != L".." && !(item.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            visit(path / name, item);
    } while (FindNextFileW(search, &item));
}

void find_detailed_files(const Program& program, const SearchEvidence& evidence,
                         const std::set<Text, OrdinalLess>& related_folders, ProgramScan& scan,
                         References& files, std::stop_token cancellation) {
    const auto product = normalized_product(program.name);
    const auto publisher = normalized_product(program.publisher);
    ProgramScan candidates;
    const auto roots = app_data_roots();
    for (const auto& path : related_folders) {
        check_cancelled(cancellation);
        if (candidates.file_count >= 10000 || inside(path, evidence.root)) continue;
        if (std::ranges::none_of(roots, [&](const auto& folder) {
            const auto base = folder.wstring();
            return !equal(path, base) && inside(path, base);
        })) continue;
        const auto root = scan_root(path);
        if (!root.empty()) scan_tree(root, candidates, cancellation, L"registered-data-folder", 10000);
    }
    if (product.size() >= 4) {
        const auto look = [&](const fs::path& path, const WIN32_FIND_DATAW& info) {
            check_cancelled(cancellation);
            if (candidates.file_count >= 10000 || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return;
            if (inside(path.wstring(), evidence.root) || normalized_product(info.cFileName) != product) return;
            scan.named_data_folders.push_back(path);
            scan_tree(path, candidates, cancellation, L"data-folder-name", 10000);
        };
        for (const auto& parent : roots) {
            visit_directory(parent, [&](const fs::path& path, const WIN32_FIND_DATAW& info) {
                look(path, info);
                if (publisher.size() >= 3 && normalized_product(info.cFileName) == publisher &&
                    info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                    visit_directory(path, look);
            });
        }
    }
    scan.warnings.insert(scan.warnings.end(), candidates.warnings.begin(), candidates.warnings.end());
    for (const auto& file : candidates.files) files.try_emplace(file.path, file.source);

    if (evidence.root.empty() && evidence.files.empty()) return;
    try {
        const Com com;
        ComPtr<IShellLinkW> link;
        check_hresult(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)),
                      L"Open the Windows shortcut reader");
        ComPtr<IPersistFile> reader;
        check_hresult(link.As(&reader), L"Read Windows shortcuts");
        Text target(32768, L'\0');
        size_t visited = 0;
        const auto walk = [&](auto&& self, const fs::path& folder, unsigned depth) -> void {
            visit_directory(folder, [&](const fs::path& path, const WIN32_FIND_DATAW& info) {
                check_cancelled(cancellation);
                if (visited >= 10000) return;
                ++visited;
                if (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                    if (depth) self(self, path, depth - 1);
                    return;
                }
                if (!equal(path.extension().wstring(), L".lnk") || FAILED(reader->Load(path.c_str(), STGM_READ))) return;
                target.front() = L'\0';
                if (link->GetPath(target.data(), static_cast<int>(target.size()), nullptr, SLGP_RAWPATH) == S_OK &&
                    evidence.contains(target.c_str())) files.try_emplace(path.wstring(), L"shortcut-target");
            });
        };
        for (const auto* id : {&FOLDERID_Programs, &FOLDERID_CommonPrograms, &FOLDERID_Desktop, &FOLDERID_PublicDesktop}) {
            try {
                const auto dir = local_path(known_folder(*id));
                if (!dir.empty()) walk(walk, dir, id == &FOLDERID_Desktop || id == &FOLDERID_PublicDesktop ? 0 : 7);
            } catch (const Failure& error) {
                if (error.code == ERROR_CANCELLED) throw;
                scan.warnings.push_back(error.message);
            }
        }
        if (visited >= 10000) scan.warnings.emplace_back(L"Detailed shortcut search reached its traversal limit.");
    } catch (const Failure& error) {
        if (error.code == ERROR_CANCELLED) throw;
        scan.warnings.push_back(error.message);
    }
}

ProgramScan scan_program_with_registry(const Program& program, const RegistrySnapshot* snapshot,
                                       std::stop_token cancellation, bool detailed = false) {
    ProgramScan scan{program_id(program), program.name};
    References files;
    RegistryReferences registry;
    scan.registry.push_back({program_registry_path(program), L"uninstall-registration",
        ProgramRegistryKey{program.scope, Text(uninstall_key) + L"\\" + program.key, {}}});
    const auto root = scan_root(program.location);
    if (!root.empty()) scan_tree(root, scan, cancellation);
    else scan.warnings.emplace_back(L"No specific local installation folder could be scanned.");

    if (program.msi) msi_links(program, files, registry, scan, cancellation, detailed);
    if (auto icon = local_path(icon_path(program.icon)); !icon.empty()) {
        // The registered icon can be a system resource shared by many programs.
        if (!inside(icon.wstring(), known_folder(FOLDERID_Windows)))
            files.try_emplace(icon.wstring(), L"display-icon");
    }
    if (program.removable && !program.msi) {
        try {
            const auto command = uninstall_command(program.uninstall);
            if (!inside(command.file.wstring(), known_folder(FOLDERID_Windows)))
                files.try_emplace(command.file.wstring(), L"uninstaller");
        } catch (const Failure&) {}
    }

    const auto root_text = root.wstring();
    if (!root_text.empty() || !files.empty()) {
        const auto fresh = snapshot ? RegistrySnapshot{} : read_registry_links(cancellation);
        const auto& links = snapshot ? *snapshot : fresh;
        scan.warnings.insert(scan.warnings.end(), links.warnings.begin(), links.warnings.end());
        for (const auto& reference : links.references) {
            check_cancelled(cancellation);
            if (!std::ranges::any_of(reference.targets, [&](const Text& target) {
                return inside(target, root_text) || files.contains(target);
            })) continue;
            if (reference.key) {
                scan.registry.push_back({reference.path, reference.source, reference.key});
                files.try_emplace(reference.key->reference, reference.source);
            } else {
                registry.try_emplace(reference.path, ProgramRegistry{reference.path, reference.source, {}, reference.probe});
            }
        }
    }
    if (detailed) {
        SearchEvidence evidence{root_text, product_code(program.key) ? program.key : Text{}};
        for (const auto& [path, source] : files) {
            if (evidence.files.size() == 16) break;
            if (!inside(path, root_text) && (View(source) == L"display-icon" || View(source) == L"uninstaller" ||
                equal(fs::path(path).extension().wstring(), L".exe"))) evidence.files.push_back(path);
        }
        std::set<Text, OrdinalLess> related_folders;
        search_registry_detailed(evidence, registry, related_folders, scan, cancellation);
        find_detailed_files(program, evidence, related_folders, scan, files, cancellation);
        merge_install_trace(program, scan, files, registry, cancellation);
    }
    std::set<Text, OrdinalLess> registered_in_tree;
    for (auto& file : scan.files) {
        const auto linked = files.find(file.path);
        if (linked == files.end()) continue;
        registered_in_tree.insert(file.path);
        if (View(linked->second).starts_with(L"install-trace-")) file.source = linked->second;
    }
    for (const auto& [name, source] : files) {
        check_cancelled(cancellation);
        if (registered_in_tree.contains(name)) continue;
        if (scan.file_count >= max_listed_files && inside(name, root_text)) continue;
        const fs::path file(name);
        if (has_reparse_ancestor(file)) continue;
        WIN32_FILE_ATTRIBUTE_DATA properties{};
        if (!GetFileAttributesExW((L"\\\\?\\" + name).c_str(), GetFileExInfoStandard, &properties) ||
            (properties.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) continue;
        add_file(scan, name, length(properties.nFileSizeHigh, properties.nFileSizeLow), source, properties.ftLastWriteTime);
    }
    if (scan.file_count > scan.files.size())
        scan.warnings.emplace_back(L"The file list is limited to 100,000 paths. The byte total includes the visited files.");
    for (auto& [key, entry] : registry) scan.registry.push_back(std::move(entry));
    return scan;
}

} // namespace

ProgramScan scan_program(const Program& program, std::stop_token cancellation) {
    return scan_program_with_registry(program, nullptr, cancellation);
}

ProgramScan scan_program_detailed(const Program& program, std::stop_token cancellation) {
    return scan_program_with_registry(program, nullptr, cancellation, true);
}

void scan_programs(std::span<const Program> programs, const std::function<void(ProgramScanSummary)>& report,
                   std::stop_token cancellation) {
    if (programs.empty()) return;
    std::optional<RegistrySnapshot> snapshot;
    try {
        snapshot = read_registry_links(cancellation);
    } catch (const Failure& error) {
        if (error.code == ERROR_CANCELLED && cancellation.stop_requested()) return;
        throw;
    }
    for (const auto& program : programs) {
        if (cancellation.stop_requested()) return;
        ProgramScanSummary summary{program_id(program), program.name};
        try {
            auto scan = scan_program_with_registry(inspect_program(summary.id), &*snapshot, cancellation);
            summary.bytes = scan.bytes;
            summary.files = scan.file_count;
            summary.registry = scan.registry.size();
            summary.warnings = std::move(scan.warnings);
        } catch (const Failure& error) {
            if (error.code == ERROR_CANCELLED && cancellation.stop_requested()) return;
            summary.error = error.message;
        }
        report(std::move(summary));
    }
}

namespace {

fs::path validated_installer(const fs::path& installer) {
    std::error_code error;
    const auto absolute = fs::absolute(installer, error);
    if (error) fail(L"The installer path is invalid.", ERROR_INVALID_PARAMETER);
    const auto local = local_path(absolute.wstring());
    if (local.empty() || has_reparse_ancestor(local) || check_path(local.wstring()).health != Health::present)
        fail(L"Select an existing local MSI or EXE installation file.", ERROR_FILE_NOT_FOUND);
    const auto extension = local.extension().wstring();
    if (!equal(extension, L".msi") && !equal(extension, L".exe"))
        fail(L"Only MSI and EXE installation files are supported.", ERROR_NOT_SUPPORTED);
    return local;
}

Command installer_command(const fs::path& path) {
    if (equal(path.extension().wstring(), L".msi"))
        return {msi_executable(), L"/i \"" + path.wstring() + L"\""};
    return {path, {}};
}

Text installer_product(const fs::path& path) {
    if (!equal(path.extension().wstring(), L".msi")) return {};
    MsiHandle database, view, row;
    if (MsiOpenDatabaseW(path.c_str(), MSIDBOPEN_READONLY, &database.handle) != ERROR_SUCCESS ||
        MsiDatabaseOpenViewW(database.handle, L"SELECT `Value` FROM `Property` WHERE `Property` = 'ProductCode'", &view.handle) != ERROR_SUCCESS ||
        MsiViewExecute(view.handle, 0) != ERROR_SUCCESS || MsiViewFetch(view.handle, &row.handle) != ERROR_SUCCESS) return {};
    wchar_t guid[39]{};
    DWORD count = static_cast<DWORD>(std::size(guid));
    if (MsiRecordGetStringW(row.handle, 1, guid, &count) != ERROR_SUCCESS || count != 38) return {};
    return product_code(guid) ? Text(guid) : Text{};
}

Text account_sid() {
    HANDLE raw = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw)) win_fail(L"Read the current account");
    const Handle token(raw);
    DWORD size = 0;
    GetTokenInformation(token.get(), TokenUser, nullptr, 0, &size);
    std::vector<BYTE> info(size);
    if (!GetTokenInformation(token.get(), TokenUser, info.data(), size, &size)) win_fail(L"Read the current account");
    PWSTR text = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<const TOKEN_USER*>(info.data())->User.Sid, &text))
        win_fail(L"Format the current account");
    const std::unique_ptr<wchar_t, decltype(&LocalFree)> holder(text, LocalFree);
    return Text(text);
}

std::optional<TracedRegistry> install_registry_path(const InstallEvent& event, View user, View classes) {
    struct Root { View prefix, label; HKEY hive; REGSAM view; View subkey_prefix; };
    const Root roots[]{
        {L"\\REGISTRY\\MACHINE\\", L"HKLM (64-bit)", HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY, {}},
        {classes, L"HKCU", HKEY_CURRENT_USER, 0, L"Software\\Classes\\"},
        {user, L"HKCU", HKEY_CURRENT_USER, 0, {}},
        {L"\\REGISTRY\\USER\\", L"HKU", HKEY_USERS, KEY_WOW64_64KEY, {}},
    };
    for (const auto& root : roots) {
        if (event.path.size() <= root.prefix.size() ||
            !equal(View(event.path).substr(0, root.prefix.size()), root.prefix)) continue;
        auto key = Text(root.subkey_prefix) + event.path.substr(root.prefix.size());
        auto label = Text(root.label) + L"\\" + key;
        if (event.value) label += L" → " + (event.value->empty() ? Text(L"(Default)") : *event.value);
        return TracedRegistry{std::move(label), {root.hive, root.view, std::move(key), event.value},
            event.operation == InstallOperation::create_key};
    }
    return {};
}

bool traced_registration(const Program& program, const TracedRegistry& entry) {
    const auto where = location(program.scope);
    if (entry.probe.root != where.root) return false;
    const View subkey = entry.probe.subkey;
    const size_t base = std::size(uninstall_key) - 1;
    if (subkey.size() > base && subkey[base] == L'\\' && equal(subkey.substr(0, base), uninstall_key))
        return program.scope != ProgramScope::machine32 && equal(subkey.substr(base + 1), program.key);
    constexpr View physical32 = L"Software\\Wow6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\";
    return program.scope == ProgramScope::machine32 && subkey.size() > physical32.size() &&
        equal(subkey.substr(0, physical32.size()), physical32) && equal(subkey.substr(physical32.size()), program.key);
}

void save_traced_program(const Program& program, View root, bool only_program, const References& files,
                         const std::vector<TracedRegistry>& registry, const std::set<Text, OrdinalLess>& deleted_files,
                         InstallTraceResult& result) {
    InstallTrace trace;
    try { trace = read_install_trace(program); }
    catch (const Failure& e) { result.warnings.push_back(program.name + L": " + e.message); }

    std::erase_if(trace.files, [&](const auto& file) { return deleted_files.contains(file.first); });
    std::set<Text, OrdinalLess> file_paths, key_paths;
    for (const auto& file : trace.files) file_paths.insert(file.first);
    for (const auto& key : trace.registry) key_paths.insert(key.path);
    const auto full = [&] { return trace.files.size() + trace.registry.size() >= trace_max_records; };
    bool limited = false;
    for (const auto& [path, kind] : files) {
        if (!only_program && !inside(path, root)) continue;
        if (full()) { limited = true; break; }
        if (file_paths.insert(path).second) trace.files.emplace_back(path, View(kind) == L"create");
    }
    for (const auto& entry : registry) {
        if (!only_program && !traced_registration(program, entry)) continue;
        if (full()) { limited = true; break; }
        if (key_paths.insert(entry.path).second) trace.registry.push_back(entry);
    }
    if (limited) result.warnings.push_back(program.name + L": The reusable install trace reached its item limit.");
    write_install_trace(program, trace);
    ++result.programs;
}

struct TraceChanges {
    struct Key {
        std::optional<TracedRegistry> key;
        std::map<Text, TracedRegistry, OrdinalLess> values;
    };
    References files;
    std::map<Text, Key, OrdinalLess> keys;
    std::set<Text, OrdinalLess> deleted_files;
    size_t file_count = 0, registry_count = 0;
};

TraceChanges replay_install_events(std::vector<InstallEvent>& events, View user, View classes) {
    TraceChanges result;
    std::set<Text, OrdinalLess> file_events, registry_events;
    // File completion events may be delivered after later operations on the same path.
    std::ranges::stable_sort(events, {}, &InstallEvent::timestamp);
    for (const auto& event : events) {
        if (event.operation < InstallOperation::create_key) {
            file_events.insert(event.path);
            if (!event.confirmed) continue;
            const auto changed_file = local_path(event.path);
            if (!changed_file.empty()) {
                const auto name = changed_file.wstring();
                if (event.operation == InstallOperation::delete_file || event.operation == InstallOperation::rename_from) {
                    result.files.erase(name);
                    result.deleted_files.insert(name);
                } else if (event.operation == InstallOperation::create_file) result.files.insert_or_assign(name, L"create");
                else result.files.try_emplace(name, L"change");
            }
        } else {
            registry_events.insert(event.path);
            if (!event.confirmed) continue;
            if (event.operation == InstallOperation::delete_key) {
                result.keys.erase(event.path);
                auto child = result.keys.lower_bound(event.path + L"\\");
                while (child != result.keys.end() && inside(child->first, event.path)) child = result.keys.erase(child);
            } else if (event.operation == InstallOperation::delete_value) {
                if (auto key = result.keys.find(event.path); key != result.keys.end() && event.value) key->second.values.erase(*event.value);
            } else if (auto entry = install_registry_path(event, user, classes)) {
                auto& key = result.keys[event.path];
                if (event.value) key.values.try_emplace(*event.value, std::move(*entry));
                else if (!key.key) key.key = std::move(entry);
            }
        }
    }
    result.file_count = file_events.size();
    result.registry_count = registry_events.size();
    return result;
}

} // namespace

InstallTraceResult trace_installation(const fs::path& installer, std::stop_token finish,
                                      const std::function<void(size_t, size_t)>& progress) {
    const auto path = validated_installer(installer);
    const auto command = installer_command(path);
    const auto product = installer_product(path);
    const auto before = list_programs();
    auto recorded = record_install_events(command.file, command.arguments, path.parent_path(), finish, progress);
    InstallTraceResult result;
    result.event_log = std::move(recorded.log);
    result.finished_early = recorded.finished_early;
    result.warnings = std::move(recorded.warnings);
    if (result.event_log.empty()) return result;
    if (recorded.exit_code && recorded.exit_code != ERROR_SUCCESS_REBOOT_REQUIRED &&
        recorded.exit_code != ERROR_SUCCESS_REBOOT_INITIATED && !recorded.finished_early)
        result.warnings.push_back(L"Installer exit code: " + std::to_wstring(recorded.exit_code));

    const auto sid = L"\\REGISTRY\\USER\\" + account_sid();
    const auto user = sid + L"\\", classes = sid + L"_Classes\\";
    auto changes = replay_install_events(recorded.events, user, classes);
    result.files = changes.file_count;
    result.registry = changes.registry_count;

    const auto after = list_programs();
    for (const auto* warnings : {&before.warnings, &after.warnings})
        result.warnings.insert(result.warnings.end(), warnings->begin(), warnings->end());
    std::vector<std::pair<const Program*, Text>> matched;
    for (const auto& program : after.entries) {
        const auto old = std::ranges::find_if(before.entries, [&](const Program& item) {
            return item.scope == program.scope && equal(item.key, program.key);
        });
        const bool changed = old == before.entries.end() || !equal(old->version, program.version) ||
            !equal(old->location, program.location) || !equal(old->uninstall, program.uninstall) ||
            !equal(old->install_date, program.install_date);
        Text native_key = program.scope == ProgramScope::user ? user : L"\\REGISTRY\\MACHINE\\";
        if (program.scope == ProgramScope::machine32)
            native_key += L"Software\\Wow6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
        else native_key += uninstall_key;
        native_key += L"\\" + program.key;
        const auto observed = changes.keys.find(native_key);
        const bool registration = observed != changes.keys.end() && (observed->second.key || !observed->second.values.empty());
        const bool package = !product.empty() && program.msi && equal(product, program.key);
        if (!registration && !changed) continue;
        const auto root = scan_root(program.location).wstring();
        bool touched = false;
        if (changed && !root.empty()) {
            const auto candidate = changes.files.lower_bound(root + L"\\");
            touched = candidate != changes.files.end() && inside(candidate->first, root);
        }
        if (registration || (changed && (package || touched))) matched.emplace_back(&program, root);
    }
    std::vector<TracedRegistry> registry;
    if (!matched.empty()) {
        for (auto& [key_path, items] : changes.keys) {
            if (items.key) registry.push_back(std::move(*items.key));
            for (auto& [name, value] : items.values) registry.push_back(std::move(value));
        }
    }
    for (const auto& [program, root] : matched) {
        try { save_traced_program(*program, root, matched.size() == 1, changes.files, registry, changes.deleted_files, result); }
        catch (const Failure& error) { result.warnings.push_back(program->name + L": " + error.message); }
    }
    return result;
}

void install_program(HWND owner, const fs::path& installer) {
    const auto path = validated_installer(installer);
    (void)launch(owner, installer_command(path), path.parent_path());
}

Handle launch_uninstaller(HWND owner, const Program& program) {
    const auto current = inspect_program(program_id(program));
    if (!equal(current.name, program.name) || current.uninstall != program.uninstall ||
        current.msi != program.msi || current.version != program.version)
        fail(L"The installed program registration changed. Refresh the list and select it again.", ERROR_REVISION_MISMATCH);
    if (!current.removable) fail(L"This program does not provide an uninstall command.", ERROR_NOT_SUPPORTED);
    const auto command = current.msi ? Command{msi_executable(), L"/x " + current.key} : uninstall_command(current.uninstall);
    return launch(owner, command, command.file.parent_path(), current.scope == ProgramScope::user);
}

void uninstall_program(HWND owner, const Program& program) { (void)launch_uninstaller(owner, program); }


namespace {

bool same_registration(const Program& a, const Program& b) {
    return a.scope == b.scope && equal(a.key, b.key) && a.name == b.name && a.version == b.version &&
           a.location == b.location && a.uninstall == b.uninstall && a.msi == b.msi;
}

bool installer_owns(const Program& program) {
    if (product_code(program.key)) return MsiQueryProductStateW(program.key.c_str()) != INSTALLSTATE_UNKNOWN;
    const auto where = location(program.scope);
    const auto path = Text(uninstall_key) + L"\\" + program.key;
    const RegKey key(where.root, path.c_str(), KEY_QUERY_VALUE | where.view);
    return key.get() && dword_value(key.get(), L"WindowsInstaller") == 1u;
}

fs::path exclusive_removal_root(const Program& selected, const fs::path& root, const ProgramList& installed) {
    if (root.empty() || !installed.warnings.empty()) return {};
    const auto path = root.wstring();
    Text volume(32768, L'\0');
    DWORD flags = 0;
    if (!GetVolumePathNameW(root.c_str(), volume.data(), static_cast<DWORD>(volume.size())) ||
        !GetVolumeInformationW(volume.c_str(), nullptr, 0, nullptr, nullptr, &flags, nullptr, 0) ||
        !(flags & FILE_PERSISTENT_ACLS)) return {};
    for (const auto* folder : {&FOLDERID_Windows, &FOLDERID_ProgramFilesCommon, &FOLDERID_ProgramFilesCommonX86,
             &FOLDERID_Desktop, &FOLDERID_Documents, &FOLDERID_Downloads, &FOLDERID_Startup, &FOLDERID_CommonStartup}) {
        if (inside(path, known_folder(*folder))) return {};
    }
    Text executable(32768, L'\0');
    const auto size = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    if (!size || size >= executable.size() || inside(View(executable.data(), size), path)) return {};
    for (const auto& other : installed.entries) {
        if (other.scope == selected.scope && equal(other.key, selected.key)) continue;
        auto other_root = local_path(other.location);
        if (!other_root.empty() && other_root.filename().empty()) other_root = other_root.parent_path();
        if (inside(other_root.wstring(), path) || inside(path, other_root.wstring()) ||
            inside(local_path(icon_path(other.icon)).wstring(), path)) return {};
        if (!other.uninstall.empty()) {
            try {
                if (inside(uninstall_command(other.uninstall).file.wstring(), path)) return {};
            } catch (const Failure&) {}
        }
    }
    return root;
}

fs::path exclusive_install_root(const Program& selected) {
    const auto root = scan_root(selected.location);
    return root.empty() ? root : exclusive_removal_root(selected, root, list_programs());
}

bool is_named_user_data_folder(const Program& program, const fs::path& folder) {
    const auto product = normalized_product(program.name);
    if (product.size() < 4 || normalized_product(folder.filename().wstring()) != product) return false;
    const auto publisher = normalized_product(program.publisher);
    const auto parent = folder.parent_path();
    for (const auto* known : {&FOLDERID_LocalAppData, &FOLDERID_RoamingAppData}) {
        const auto base = local_path(known_folder(*known));
        if (base.empty()) continue;
        if (!equal(parent.wstring(), base.wstring()) &&
            !(publisher.size() >= 3 && normalized_product(parent.filename().wstring()) == publisher &&
              equal(parent.parent_path().wstring(), base.wstring()))) continue;
        const auto path = folder.wstring();
        for (const auto* shared : {L"Temp", L"Packages", L"Programs", L"CrashDumps", L"VirtualStore", L"Microsoft\\Windows"})
            if (inside(path, (base / shared).wstring())) return false;
        if (equal(path, (base / L"Microsoft").wstring())) return false;
        return true;
    }
    return false;
}

fs::path exclusive_data_folder(const Program& program, const fs::path& folder, const ProgramList& installed) {
    if (!is_named_user_data_folder(program, folder)) return {};
    const auto product = normalized_product(program.name);
    if (std::ranges::any_of(installed.entries, [&](const Program& other) {
        return (other.scope != program.scope || !equal(other.key, program.key)) && normalized_product(other.name) == product;
    })) return {};
    return exclusive_removal_root(program, scan_root(folder.wstring()), installed);
}

const fs::path* removal_root(const ProgramForcePlan& plan, View path) {
    if (inside(path, plan.exclusive_root.wstring())) return &plan.exclusive_root;
    for (const auto& folder : plan.removable_data_folders)
        if (inside(path, folder.wstring())) return &folder;
    return nullptr;
}

bool supported_registry_key(View subkey) {
    for (const auto* prefix : {uninstall_key, app_paths}) {
        const size_t size = wcslen(prefix);
        if (subkey.size() > size + 1 && equal(subkey.substr(0, size), prefix) && subkey[size] == L'\\') {
            const auto tail = subkey.substr(size + 1);
            return !tail.empty() && tail.find_first_of(L'\\') == View::npos && tail.find(L'\0') == View::npos;
        }
    }
    return false;
}

void permanently_delete_file(const ProgramFile& expected, const fs::path& root, Text& resolved) {
    const fs::path path(expected.path);
    if (!inside(expected.path, root.wstring()) || equal(expected.path, root.wstring()) || has_reparse_ancestor(path))
        fail(L"The file is outside the verified folder or uses a filesystem link.", ERROR_REVISION_MISMATCH);
    const auto full = L"\\\\?\\" + expected.path;
    const Handle file(CreateFileW(full.c_str(), DELETE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ,
                                  nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file) win_fail(L"Open file for permanent deletion");
    BY_HANDLE_FILE_INFORMATION info{};
    const auto count = GetFinalPathNameByHandleW(file.get(), resolved.data(), static_cast<DWORD>(resolved.size()),
                                                 FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!GetFileInformationByHandle(file.get(), &info) || !count || count >= resolved.size() ||
        !equal(View(resolved.data(), count), full) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        expected.bytes != length(info.nFileSizeHigh, info.nFileSizeLow) ||
        expected.modified != filetime_value(info.ftLastWriteTime))
        fail(L"The file changed after the preview.", ERROR_REVISION_MISMATCH);
    FILE_DISPOSITION_INFO deletion{TRUE};
    if (!SetFileInformationByHandle(file.get(), FileDispositionInfo, &deletion, sizeof(deletion)))
        win_fail(L"Permanently delete the file");
}

bool registry_link(HKEY key) {
    DWORD type = 0;
    const auto status = RegQueryValueExW(key, L"SymbolicLinkValue", nullptr, &type, nullptr, nullptr);
    if (status == ERROR_SUCCESS) return type == REG_LINK;
    if (absent(status)) return false;
    win_fail(L"Check for a registry link", status);
}

void verify_registry_tree(HKEY key, REGSAM view, size_t& remaining, unsigned depth = 0) {
    if (!remaining || depth > 64) fail(L"The registry tree exceeds the deletion limit.", ERROR_INVALID_DATA);
    --remaining;
    if (registry_link(key)) fail(L"The registry tree contains a symbolic link.", ERROR_INVALID_DATA);
    wchar_t name[256]{};
    for (DWORD index = 0;; ++index) {
        DWORD length = static_cast<DWORD>(std::size(name));
        const auto status = RegEnumKeyExW(key, index, name, &length, nullptr, nullptr, nullptr, nullptr);
        if (status == ERROR_NO_MORE_ITEMS) break;
        if (status != ERROR_SUCCESS) win_fail(L"Inspect registry children before deletion", status);
        const RegKey child(key, name, KEY_READ | view, REG_OPTION_OPEN_LINK);
        if (!child.get()) fail(L"The registry tree changed after the preview.", ERROR_REVISION_MISMATCH);
        verify_registry_tree(child.get(), view, remaining, depth + 1);
    }
}

void delete_registry_tree(HKEY parent, const wchar_t* name, REGSAM view, size_t& remaining, unsigned depth = 0) {
    if (!remaining || depth > 64) fail(L"The registry tree changed during deletion.", ERROR_REVISION_MISMATCH);
    --remaining;
    const RegKey key(parent, name, KEY_READ | KEY_WRITE | DELETE | view, REG_OPTION_OPEN_LINK);
    if (!key.get() || registry_link(key.get()))
        fail(L"A registry key changed during deletion.", ERROR_REVISION_MISMATCH);
    for (;;) {
        wchar_t child[256]{};
        DWORD count = static_cast<DWORD>(std::size(child));
        const auto status = RegEnumKeyExW(key.get(), 0, child, &count, nullptr, nullptr, nullptr, nullptr);
        if (status == ERROR_NO_MORE_ITEMS) break;
        if (status != ERROR_SUCCESS) win_fail(L"Inspect registry children during deletion", status);
        delete_registry_tree(key.get(), child, view, remaining, depth + 1);
    }
    const auto status = RegDeleteKeyExW(parent, name, view, 0);
    if (status != ERROR_SUCCESS) win_fail(L"Permanently delete the registry key", status);
}

void permanently_delete_registry(const ProgramRegistryKey& target, const Program& program) {
    const auto where = location(target.scope);
    const auto slash = target.subkey.find_last_of(L'\\');
    const auto parent_path = target.subkey.substr(0, slash), leaf = target.subkey.substr(slash + 1);
    std::vector<std::unique_ptr<RegKey>> opened;
    HKEY parent = where.root;
    for (View remaining = parent_path; !remaining.empty();) {
        const auto separator = remaining.find(L'\\');
        const Text part(remaining.substr(0, separator));
        const REGSAM access = separator == View::npos ? KEY_READ | KEY_WRITE | DELETE : KEY_READ;
        auto key = std::make_unique<RegKey>(parent, part.c_str(), access | where.view, REG_OPTION_OPEN_LINK);
        if (!key->get() || registry_link(key->get()))
            fail(L"The registry parent changed after the preview.", ERROR_REVISION_MISMATCH);
        parent = key->get();
        opened.push_back(std::move(key));
        if (separator == View::npos) break;
        remaining.remove_prefix(separator + 1);
    }
    const RegKey key(parent, leaf.c_str(), KEY_READ | KEY_WRITE | DELETE | where.view, REG_OPTION_OPEN_LINK);
    if (!key.get() || registry_link(key.get()))
        fail(L"The registry key changed after the preview.", ERROR_REVISION_MISMATCH);
    const bool uninstall = target.scope == program.scope && equal(parent_path, uninstall_key) && equal(leaf, program.key);
    if (uninstall) {
        const auto current = read_program(program.scope, program.key, key.get());
        if (!current || !same_registration(*current, program))
            fail(L"The program registration changed after the preview.", ERROR_REVISION_MISMATCH);
    } else if (!equal(local_path(string_value(key.get(), nullptr)).wstring(), target.reference)) {
        fail(L"The App Paths target changed after the preview.", ERROR_REVISION_MISMATCH);
    }
    size_t remaining = 10000;
    verify_registry_tree(key.get(), where.view, remaining);
    remaining = 10000;
    delete_registry_tree(parent, leaf.c_str(), where.view, remaining);
}

} // namespace

bool program_unregistered(const Program& program) {
    const auto where = location(program.scope);
    const auto path = Text(uninstall_key) + L"\\" + program.key;
    const RegKey registration(where.root, path.c_str(), KEY_QUERY_VALUE | where.view);
    return !registration.get() && !installer_owns(program);
}

ProgramForcePlan plan_uninstall_review(const Program& program, std::stop_token cancellation) {
    const auto current = inspect_program(program_id(program));
    if (!same_registration(current, program))
        fail(L"The program registration changed. Refresh the list and select it again.", ERROR_REVISION_MISMATCH);
    ProgramForcePlan plan{current, has_install_trace(current) ?
        scan_program_detailed(current, cancellation) : scan_program(current, cancellation)};
    plan.exclusive_root = exclusive_install_root(current);
    plan.leftovers = true;
    return plan;
}

ProgramForcePlan scan_uninstall_leftovers(ProgramForcePlan before, std::stop_token cancellation) {
    ProgramForcePlan after{std::move(before.program), ProgramScan{before.scan.id, before.scan.name}};
    after.leftovers = true;
    after.scan.warnings = std::move(before.scan.warnings);
    const bool unregistered = program_unregistered(after.program);
    if (!unregistered) after.restriction = L"still-registered";
    else if (!before.exclusive_root.empty() && exclusive_install_root(after.program) == before.exclusive_root)
        after.exclusive_root = std::move(before.exclusive_root);
    else after.restriction = L"no-exclusive-folder";
    const auto root = after.exclusive_root.wstring();
    size_t unreadable = 0;
    for (auto& file : before.scan.files) {
        check_cancelled(cancellation);
        WIN32_FILE_ATTRIBUTE_DATA current{};
        if (!GetFileAttributesExW((L"\\\\?\\" + file.path).c_str(), GetFileExInfoStandard, &current)) {
            if (!absent(GetLastError())) ++unreadable;
            continue;
        }
        if (current.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        const auto size = length(current.nFileSizeHigh, current.nFileSizeLow);
        const auto modified = filetime_value(current.ftLastWriteTime);
        const bool eligible = inside(file.path, root) &&
            file.bytes == size && file.modified == modified && !has_reparse_ancestor(fs::path(file.path));
        after.can_remove_file.push_back(eligible);
        after.scan.bytes += size;
        file.bytes = size;
        after.scan.files.push_back(std::move(file));
    }
    after.scan.file_count = after.scan.files.size();
    for (auto& entry : before.scan.registry) {
        check_cancelled(cancellation);
        bool eligible = false;
        try {
            if (entry.key) {
                const auto& target = *entry.key;
                const auto where = location(target.scope);
                const RegKey live(where.root, target.subkey.c_str(), KEY_QUERY_VALUE | where.view);
                if (!live.get()) continue;
                if (entry.source == View(L"app-paths")) {
                    if (!equal(local_path(string_value(live.get(), nullptr)).wstring(), target.reference)) continue;
                    eligible = inside(target.reference, root) && supported_registry_key(target.subkey);
                }
            } else if (entry.probe) {
                const auto& target = *entry.probe;
                const RegKey live(target.root, target.subkey.c_str(), KEY_QUERY_VALUE | target.view);
                if (!live.get()) continue;
                if (target.value) {
                    DWORD size = 0;
                    const auto status = RegQueryValueExW(live.get(), target.value->c_str(), nullptr, nullptr, nullptr, &size);
                    if (absent(status)) continue;
                    if (status != ERROR_SUCCESS) win_fail(L"Read remaining registry entry", status);
                    if (target.expected && string_value(live.get(), target.value->c_str()) != *target.expected) continue;
                }
            } else {
                ++unreadable;
                continue;
            }
        } catch (const Failure&) {
            ++unreadable;
            continue;
        }
        after.can_remove_registry.push_back(eligible);
        after.scan.registry.push_back(std::move(entry));
    }
    if (unreadable)
        after.scan.warnings.push_back(L"제거 후 확인할 수 없는 경로 " + std::to_wstring(unreadable) + L"개");
    return after;
}

ProgramForcePlan plan_program_removal(const Program& program, std::stop_token cancellation) {
    ProgramForcePlan plan{program, scan_program_detailed(program, cancellation)};
    plan.can_remove_file.resize(plan.scan.files.size());
    plan.can_remove_registry.resize(plan.scan.registry.size());
    if (installer_owns(program)) {
        plan.restriction = L"msi-managed";
        return plan;
    }
    const auto installed = list_programs();
    plan.exclusive_root = exclusive_removal_root(program, scan_root(program.location), installed);
    for (const auto& folder : plan.scan.named_data_folders) {
        auto data = exclusive_data_folder(program, folder, installed);
        if (!data.empty() && std::ranges::none_of(plan.removable_data_folders, [&](const fs::path& other) {
            return equal(data.wstring(), other.wstring());
        })) plan.removable_data_folders.push_back(std::move(data));
    }
    const auto root = plan.exclusive_root.wstring();
    if (root.empty()) plan.restriction = L"no-exclusive-folder";
    for (size_t i = 0; i < plan.scan.files.size(); ++i)
        plan.can_remove_file[i] = removal_root(plan, plan.scan.files[i].path) != nullptr;
    for (size_t i = 0; i < plan.scan.registry.size(); ++i) {
        const auto& entry = plan.scan.registry[i];
        plan.can_remove_registry[i] = entry.key && supported_registry_key(entry.key->subkey) &&
            (entry.source == View(L"uninstall-registration") || inside(entry.key->reference, root));
    }
    return plan;
}

ProgramForceSelection all_program_targets(const ProgramForcePlan& plan) {
    ProgramForceSelection result;
    for (size_t i = 0; i < plan.can_remove_file.size(); ++i)
        if (plan.can_remove_file[i]) result.files.push_back(i);
    for (size_t i = 0; i < plan.can_remove_registry.size(); ++i)
        if (plan.can_remove_registry[i]) result.registry.push_back(i);
    return result;
}

ProgramForceResult force_remove_program(const ProgramForcePlan& plan, const ProgramForceSelection& selection) {
    if (selection.files.empty() && selection.registry.empty())
        fail(L"Select an eligible file or registry entry.", ERROR_INVALID_PARAMETER);
    if (!elevated()) fail(L"Run SystemInfo as administrator.", ERROR_ELEVATION_REQUIRED);
    auto current = plan.leftovers ? plan.program : inspect_program(program_id(plan.program));
    if (plan.leftovers ? !program_unregistered(current) : !same_registration(current, plan.program) || installer_owns(current))
        fail(L"The registration changed, remains installed or is owned by Windows Installer.", ERROR_REVISION_MISMATCH);
    bool needs_install_folder = false;
    for (const auto index : selection.registry) {
        if (index >= plan.can_remove_registry.size() || !plan.can_remove_registry[index])
            fail(L"The selected registry entry is not eligible for removal.", ERROR_INVALID_PARAMETER);
        if (plan.leftovers && plan.scan.registry[index].source != View(L"app-paths"))
            fail(L"This registry entry is available for review only.", ERROR_INVALID_PARAMETER);
        needs_install_folder |= plan.scan.registry[index].source == View(L"app-paths");
    }

    std::set<size_t> seen_files, seen_registry;
    std::vector<const fs::path*> roots;
    roots.reserve(selection.files.size());
    std::set<const fs::path*> data_folders;
    for (const auto index : selection.files) {
        if (index >= plan.can_remove_file.size() || !plan.can_remove_file[index] || !seen_files.insert(index).second)
            fail(L"The selected file is not eligible for removal.", ERROR_INVALID_PARAMETER);
        const auto* root = removal_root(plan, plan.scan.files[index].path);
        if (!root) fail(L"The selected file is outside the verified folders.", ERROR_INVALID_PARAMETER);
        roots.push_back(root);
        if (root == &plan.exclusive_root) needs_install_folder = true;
        else data_folders.insert(root);
    }
    if (needs_install_folder || !data_folders.empty()) {
        const auto installed = list_programs();
        if (needs_install_folder && (plan.exclusive_root.empty() ||
            exclusive_removal_root(current, scan_root(current.location), installed) != plan.exclusive_root))
            fail(L"The installation folder changed or is shared.", ERROR_REVISION_MISMATCH);
        for (const auto* folder : data_folders) {
            if (exclusive_data_folder(current, *folder, installed) != *folder)
                fail(L"The data folder changed or is shared: " + folder->wstring(), ERROR_REVISION_MISMATCH);
        }
    }
    for (const auto index : selection.registry) {
        const auto& entry = plan.scan.registry[index];
        if (!seen_registry.insert(index).second || !entry.key || !supported_registry_key(entry.key->subkey))
            fail(L"The selected registry key is not eligible for removal.", ERROR_INVALID_PARAMETER);
    }

    ProgramForceResult result;
    Text resolved(selection.files.empty() ? 0 : 32768, L'\0');
    for (size_t i = 0; i < selection.files.size(); ++i) {
        const auto& file = plan.scan.files[selection.files[i]];
        try {
            permanently_delete_file(file, *roots[i], resolved);
            ++result.changed;
        } catch (const Failure& error) { result.errors.push_back(file.path + L": " + error.message); }
    }
    for (const auto index : selection.registry) {
        const auto& entry = plan.scan.registry[index];
        try {
            permanently_delete_registry(*entry.key, current);
            ++result.changed;
        } catch (const Failure& error) { result.errors.push_back(entry.path + L": " + error.message); }
    }
    return result;
}

namespace {

constexpr wchar_t classes_key[] = L"Software\\Classes";
constexpr wchar_t explorer_file_exts[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts";
constexpr wchar_t open_verb[] = L"\\shell\\open";
constexpr wchar_t open_command[] = L"\\shell\\open\\command";
constexpr ProgramScope association_scopes[]{ProgramScope::user, ProgramScope::machine64};

bool registry_cleanup_name(View name) {
    return !name.empty() && name != L"." && name != L".." &&
           name.find_first_of(L"\\/\r\n[]") == View::npos;
}

Text association_path(ProgramScope scope, View subkey) {
    return Text(location(scope).label) + L"\\" + Text(subkey);
}

Text registry_cleanup_path(RegistryCleanupKind kind, ProgramScope scope, View subkey) {
    if (kind == RegistryCleanupKind::app_paths && scope == ProgramScope::machine64)
        return L"HKLM\\" + Text(subkey);
    return association_path(scope, subkey);
}

using RegistryHandle = std::unique_ptr<std::remove_pointer_t<HKEY>, decltype(&RegCloseKey)>;

bool registry_value_absent(HKEY key, const wchar_t* name) {
    DWORD size = 0;
    return RegQueryValueExW(key, name, nullptr, nullptr, nullptr, &size) == ERROR_FILE_NOT_FOUND;
}

Text association_class(ProgramScope scope, View path) {
    constexpr View prefix = L"Software\\Classes\\";
    constexpr View applications = L"Applications\\";
    if ((scope != ProgramScope::user && scope != ProgramScope::machine64) ||
        !path.starts_with(prefix) || !path.ends_with(open_command) ||
        path.size() <= prefix.size() + View(open_command).size() ||
        path.find(L'\0') != View::npos)
        fail(L"Invalid file association registry path.", ERROR_INVALID_PARAMETER);
    const auto parent = path.substr(0, path.size() - View(open_command).size());
    const auto id = parent.substr(prefix.size());
    if (!registry_cleanup_name(id) &&
        !(id.starts_with(applications) && registry_cleanup_name(id.substr(applications.size()))))
        fail(L"Invalid file association identifier.", ERROR_INVALID_PARAMETER);
    return Text(parent);
}

bool executable_registration_name(View name) {
    if (name.size() <= 4 || !registry_cleanup_name(name) || name.find(L'\0') != View::npos) return false;
    const auto extension = name.substr(name.size() - 4);
    return equal(extension, L".exe") || equal(extension, L".com");
}

Text registry_cleanup_registration(RegistryCleanupKind kind, ProgramScope scope, View subkey) {
    if (kind == RegistryCleanupKind::file_association)
        return association_class(scope, subkey).substr(View(L"Software\\Classes\\").size());

    const auto prefix_size = View(app_paths).size();
    if ((scope != ProgramScope::user && scope != ProgramScope::machine64) ||
        subkey.size() <= prefix_size + 1 || subkey[prefix_size] != L'\\' ||
        !equal(subkey.substr(0, prefix_size), app_paths) ||
        !executable_registration_name(subkey.substr(prefix_size + 1)))
        fail(L"Invalid App Paths registry path.", ERROR_INVALID_PARAMETER);
    return Text(subkey.substr(prefix_size + 1));
}

void check_registry_cleanup_status(LSTATUS status, const wchar_t* action) {
    if (status == ERROR_SUCCESS) return;
    if (status == ERROR_TRANSACTIONAL_CONFLICT || status == ERROR_TRANSACTION_NOT_ACTIVE ||
        status == ERROR_TRANSACTION_ALREADY_ABORTED || status == ERROR_KEY_DELETED)
        fail(L"The registry entry changed during the operation.", ERROR_REVISION_MISMATCH);
    win_fail(action, status);
}

struct RegistryCleanupTransaction {
    Handle transaction{CreateTransaction(nullptr, nullptr, 0, 0, 0, 0, nullptr)};
    RegistryHandle key{nullptr, RegCloseKey};

    RegistryCleanupTransaction(HKEY opened, ProgramScope scope) {
        if (!transaction) win_fail(L"Start registry cleanup transaction");
        HKEY transacted{};
        // Reopen the already verified key itself so a changed or linked parent cannot redirect the write.
        const auto status = RegOpenKeyTransactedW(opened, L"", 0, KEY_QUERY_VALUE | KEY_SET_VALUE | location(scope).view,
                                                  &transacted, transaction.get(), nullptr);
        check_registry_cleanup_status(status, L"Open registry cleanup transaction key");
        key.reset(transacted);
    }

    void commit() {
        if (!CommitTransaction(transaction.get()))
            check_registry_cleanup_status(GetLastError(), L"Commit registry cleanup transaction");
    }
};

ULONGLONG registry_key_stamp(HKEY key) {
    FILETIME last_write{};
    check_registry_cleanup_status(RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
        nullptr, nullptr, nullptr, nullptr, &last_write), L"Read registry key revision");
    return filetime_value(last_write);
}

RegistryHandle open_registry_component(HKEY parent, const Text& name, REGSAM access) {
    HKEY raw{};
    const auto code = RegOpenKeyExW(parent, name.c_str(), REG_OPTION_OPEN_LINK, access, &raw);
    if (absent(code)) return {nullptr, RegCloseKey};
    if (code != ERROR_SUCCESS) win_fail(L"Open registry key", code);
    RegistryHandle key(raw, RegCloseKey);
    DWORD type = 0, size = 0;
    const auto link = RegQueryValueExW(raw, L"SymbolicLinkValue", nullptr, &type, nullptr, &size);
    if (link == ERROR_SUCCESS && type == REG_LINK) return {nullptr, RegCloseKey};
    if (link != ERROR_SUCCESS && !absent(link)) win_fail(L"Inspect registry key", link);
    return key;
}

RegistryHandle open_registry_cleanup_key(ProgramScope scope, View path, REGSAM final_access = 0) {
    const auto where = location(scope);
    HKEY root = where.root;
    Text user_path;
    constexpr View classes_prefix = L"Software\\Classes\\";
    if (scope == ProgramScope::user && (path == classes_key || path.starts_with(classes_prefix))) {
        // HKCU\Software\Classes is Windows' link to the account's classes hive.
        static const Text user_classes = account_sid() + L"_Classes";
        user_path = user_classes;
        if (path.size() >= classes_prefix.size()) user_path += L"\\" + Text(path.substr(classes_prefix.size()));
        root = HKEY_USERS;
        path = user_path;
    }
    RegistryHandle parent(nullptr, RegCloseKey);
    while (!path.empty()) {
        const auto slash = path.find(L'\\');
        const Text name(path.substr(0, slash));
        auto child = open_registry_component(parent ? parent.get() : root, name,
            KEY_QUERY_VALUE | KEY_ENUMERATE_SUB_KEYS | where.view | (slash == View::npos ? final_access : 0));
        if (!child) return child;
        parent = std::move(child);
        if (slash == View::npos) break;
        path.remove_prefix(slash + 1);
    }
    return parent;
}

Text missing_association_executable(View value, ProgramScope scope) {
    const auto start = value.find_first_not_of(L" \t");
    if (start == View::npos) return {};
    const auto command = value.substr(start);
    View executable;
    if (command.front() == L'"') {
        const auto end = command.find(L'"', 1);
        if (end == View::npos || (end + 1 < command.size() && command[end + 1] != L' ' && command[end + 1] != L'\t'))
            return {};
        executable = command.substr(1, end - 1);
    } else {
        for (size_t end = command.find_first_of(L" \t");; end = command.find_first_of(L" \t", end + 1)) {
            const auto part = command.substr(0, end);
            if (part.size() >= 4 && (equal(part.substr(part.size() - 4), L".exe") ||
                                    equal(part.substr(part.size() - 4), L".com"))) {
                if (!executable.empty()) return {};
                executable = part;
            }
            if (end == View::npos || command[end + 1] == L'"') break;
        }
    }
    if (executable.empty() || (scope != ProgramScope::user && executable.find(L'%') != View::npos)) return {};
    auto path = expand(executable);
    if (path.size() < 8 || path[1] != L':' || path[2] != L'\\' ||
        path.find_first_of(L"\"%*?<>|/\r\n\t") != Text::npos || path.find(L':', 2) != Text::npos ||
        (!equal(View(path).substr(path.size() - 4), L".exe") && !equal(View(path).substr(path.size() - 4), L".com")))
        return {};
    const fs::path file(path);
    if (!missing_local_path(file)) return {};
    if (command.front() != L'"') {
        if (executable.find(L'%') != View::npos && path.find(L' ') != Text::npos) return {};
        for (auto space = path.find(L' '); space != Text::npos; space = path.find(L' ', space + 1)) {
            const Text prefix = path.substr(0, space);
            if (!missing_local_path(prefix) || !missing_local_path(prefix + L".exe")) return {};
        }
    }
    return path;
}

std::optional<std::pair<DWORD, Text>> registry_default_string(HKEY command) {
    DWORD type = 0, size = 0;
    auto status = RegQueryValueExW(command, nullptr, nullptr, &type, nullptr, &size);
    if (absent(status)) return {};
    check_registry_cleanup_status(status, L"Read default registry value");
    if ((type != REG_SZ && type != REG_EXPAND_SZ) || size < sizeof(wchar_t) ||
        size > 65536 || size % sizeof(wchar_t)) return {};
    Text value(size / sizeof(wchar_t), L'\0');
    status = RegQueryValueExW(command, nullptr, nullptr, &type, reinterpret_cast<BYTE*>(value.data()), &size);
    if (absent(status) || status == ERROR_MORE_DATA) return {};
    check_registry_cleanup_status(status, L"Read default registry value");
    if ((type != REG_SZ && type != REG_EXPAND_SZ) || size != value.size() * sizeof(wchar_t) ||
        value.back() != L'\0' || value.find(L'\0') != value.size() - 1) return {};
    return std::pair(type, std::move(value));
}

std::optional<RegistryCleanupEntry> inspect_association(ProgramScope scope, View class_key, HKEY command) {
    DWORD values = 0;
    check_registry_cleanup_status(RegQueryInfoKeyW(command, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
        &values, nullptr, nullptr, nullptr, nullptr), L"Inspect file association command");
    // Advertised MSI and DelegateExecute handlers carry additional values in this key.
    if (values != 1) return {};
    const auto raw = registry_default_string(command);
    if (!raw) return {};
    const auto& [type, value] = *raw;
    auto executable = missing_association_executable(View(value).substr(0, value.size() - 1), scope);
    if (executable.empty()) return {};
    const auto* bytes = reinterpret_cast<const BYTE*>(value.data());
    const auto subkey = Text(class_key) + open_command;
    // A verb can be merged across HKCU and HKLM. Leave alternate activation methods in place.
    for (const auto layer : association_scopes) {
        const auto registered = open_registry_cleanup_key(layer, class_key);
        if (!registered) continue;
        if (!registry_value_absent(registered.get(), L"URL Protocol")) return {};
        const auto verb = Text(class_key) + open_verb;
        for (const auto* child : {L"\\ddeexec", L"\\DropTarget"})
            if (open_registry_cleanup_key(layer, verb + child)) return {};
        const auto layer_command = open_registry_cleanup_key(layer, subkey);
        if (layer_command) {
            for (const auto* name : {L"DelegateExecute", L"command"})
                if (!registry_value_absent(layer_command.get(), name)) return {};
        }
    }
    return RegistryCleanupEntry{scope, subkey, association_path(scope, subkey), {}, std::move(executable), type,
        std::vector<BYTE>(bytes, bytes + value.size() * sizeof(wchar_t)), value.substr(0, value.size() - 1),
        Text(class_key.substr(View(L"Software\\Classes\\").size())), {}};
}

std::optional<RegistryCleanupEntry> inspect_app_path(ProgramScope scope, const Text& subkey, HKEY key) {
    const auto raw = registry_default_string(key);
    if (!raw) return {};
    const auto& [type, value] = *raw;
    const auto command = View(value).substr(0, value.size() - 1);
    auto target = path_argument(command);
    if (target.find(L'%') != Text::npos) {
        // The machine registration is shared by users and by both process architectures.
        if (scope != ProgramScope::user || type != REG_EXPAND_SZ) return {};
        target = expand(target);
    }
    constexpr auto kind = RegistryCleanupKind::app_paths;
    const fs::path file(target);
    if (!executable_registration_name(file.filename().native()) || !missing_local_path(file)) return {};
    const auto* bytes = reinterpret_cast<const BYTE*>(value.data());
    return RegistryCleanupEntry{scope, subkey, registry_cleanup_path(kind, scope, subkey), {}, std::move(target), type,
        std::vector<BYTE>(bytes, bytes + value.size() * sizeof(wchar_t)), Text(command),
        registry_cleanup_registration(kind, scope, subkey), {}};
}

void append_registry_cleanup_backup(Text& backup, const RegistryCleanupEntry& entry) {
    backup += entry.scope == ProgramScope::user ? L"[HKEY_CURRENT_USER\\" : L"[HKEY_LOCAL_MACHINE\\";
    backup += entry.subkey + (entry.type == REG_SZ ? L"]\r\n@=hex(1):" : L"]\r\n@=hex(2):");
    constexpr wchar_t hex[] = L"0123456789abcdef";
    for (size_t i = 0; i < entry.value.size(); ++i) {
        if (i) backup += i % 20 ? L"," : L",\\\r\n  ";
        backup += hex[entry.value[i] >> 4];
        backup += hex[entry.value[i] & 15];
    }
    backup += L"\r\n\r\n";
}

} // namespace

View association_source_name(AssociationSource source) {
    switch (source) {
    case AssociationSource::extension_default: return L"extension-default";
    case AssociationSource::direct_extension: return L"extension-command";
    case AssociationSource::open_with: return L"open-with";
    case AssociationSource::user_choice: return L"user-choice";
    case AssociationSource::application: return L"application-registration";
    }
    return {};
}

View registry_cleanup_state_name(RegistryCleanupState state) {
    switch (state) {
    case RegistryCleanupState::pending: return L"pending";
    case RegistryCleanupState::removed: return L"removed";
    case RegistryCleanupState::restored: return L"restored";
    case RegistryCleanupState::conflict: return L"conflict";
    }
    return {};
}

RegistryCleanupScan scan_broken_associations(std::stop_token cancellation) {
    RegistryCleanupScan result;
    std::map<Text, std::vector<AssociationReference>, OrdinalLess> classes;
    const auto record = [&](const Text& id, const Text& extension, ProgramScope scope, AssociationSource source) {
        if (registry_cleanup_name(id) || (id.size() > 13 && equal(View(id).substr(0, 13), L"Applications\\") &&
                                    registry_cleanup_name(View(id).substr(13))))
            classes[id].push_back({extension, scope, source});
    };
    const auto scan_keys = [&](ProgramScope scope, const wchar_t* base, const auto& callback) {
        try {
            subkeys(scope, base, [&](HKEY, const Text& name) {
                check_cancelled(cancellation);
                if (!registry_cleanup_name(name)) return;
                try { callback(name); }
                catch (const Failure& error) {
                    result.warnings.push_back(association_path(scope, Text(base) + L"\\" + name) + L": " + error.message);
                }
            });
        } catch (const Failure& error) {
            if (error.code == ERROR_CANCELLED) throw;
            result.warnings.push_back(association_path(scope, base) + L": " + error.message);
        }
    };
    for (const auto scope : association_scopes) {
        scan_keys(scope, classes_key, [&](const Text& extension) {
            if (extension.front() != L'.') return;
            const auto path = Text(classes_key) + L"\\" + extension;
            const auto key = open_registry_cleanup_key(scope, path);
            if (!key) return;
            record(extension, extension, scope, AssociationSource::direct_extension);
            record(string_value(key.get(), nullptr), extension, scope, AssociationSource::extension_default);
            const auto alternatives = open_registry_cleanup_key(scope, path + L"\\OpenWithProgids");
            if (!alternatives) return;
            Text name(16384, L'\0');
            for (DWORD i = 0;; ++i) {
                DWORD length = static_cast<DWORD>(name.size());
                const auto status = RegEnumValueW(alternatives.get(), i, name.data(), &length, nullptr, nullptr, nullptr, nullptr);
                if (status == ERROR_NO_MORE_ITEMS) break;
                if (status != ERROR_SUCCESS) win_fail(L"Read alternate file associations", status);
                record(Text(name.data(), length), extension, scope, AssociationSource::open_with);
            }
        });
        scan_keys(scope, L"Software\\Classes\\Applications", [&](const Text& name) {
            record(L"Applications\\" + name, {}, scope, AssociationSource::application);
        });
    }
    scan_keys(ProgramScope::user, explorer_file_exts, [&](const Text& extension) {
        if (extension.front() != L'.') return;
        const auto choice = open_registry_cleanup_key(ProgramScope::user, Text(explorer_file_exts) + L"\\" + extension + L"\\UserChoice");
        if (choice) record(string_value(choice.get(), L"ProgId"), extension, ProgramScope::user, AssociationSource::user_choice);
    });
    for (const auto& [id, references] : classes) {
        check_cancelled(cancellation);
        const auto class_key = Text(classes_key) + L"\\" + id;
        const auto subkey = class_key + open_command;
        for (const auto scope : association_scopes) {
            try {
                const auto key = open_registry_cleanup_key(scope, subkey);
                if (!key) continue;
                auto entry = inspect_association(scope, class_key, key.get());
                if (!entry) continue;
                std::set<Text, OrdinalLess> extensions;
                for (const auto& reference : references) {
                    if (reference.source == AssociationSource::application && reference.scope != scope) continue;
                    if (!reference.extension.empty()) extensions.insert(reference.extension);
                    entry->references.push_back(reference);
                }
                for (const auto& extension : extensions) {
                    if (!entry->extensions.empty()) entry->extensions += L", ";
                    entry->extensions += extension;
                }
                result.entries.push_back(std::move(*entry));
            } catch (const Failure& error) {
                result.warnings.push_back(association_path(scope, subkey) + L": " + error.message);
            }
        }
    }
    return result;
}

RegistryCleanupScan scan_broken_app_paths(std::stop_token cancellation) {
    RegistryCleanupScan result;
    constexpr auto kind = RegistryCleanupKind::app_paths;
    // On supported Windows versions, HKLM App Paths is shared between native and WOW64 callers.
    for (const auto scope : association_scopes) {
        check_cancelled(cancellation);
        try {
            const auto root = open_registry_cleanup_key(scope, app_paths);
            if (!root) continue;
            wchar_t name[256]{};
            for (DWORD index = 0;; ++index) {
                check_cancelled(cancellation);
                DWORD length = static_cast<DWORD>(std::size(name));
                const auto status = RegEnumKeyExW(root.get(), index, name, &length, nullptr, nullptr, nullptr, nullptr);
                if (status == ERROR_NO_MORE_ITEMS) break;
                check_registry_cleanup_status(status, L"Enumerate App Paths registrations");
                const View alias(name, length);
                if (!executable_registration_name(alias)) continue;
                const auto subkey = Text(app_paths) + L"\\" + Text(alias);
                try {
                    const auto key = open_registry_cleanup_key(scope, subkey);
                    if (!key) continue;
                    if (auto entry = inspect_app_path(scope, subkey, key.get()))
                        result.entries.push_back(std::move(*entry));
                } catch (const Failure& error) {
                    result.warnings.push_back(registry_cleanup_path(kind, scope, subkey) + L": " + error.message);
                }
            }
        } catch (const Failure& error) {
            if (error.code == ERROR_CANCELLED) throw;
            result.warnings.push_back(registry_cleanup_path(kind, scope, app_paths) + L": " + error.message);
        }
    }
    std::ranges::sort(result.entries, [](const auto& a, const auto& b) {
        return OrdinalLess{}(a.registry_path, b.registry_path);
    });
    return result;
}

CleanupResult clean_registry_entries(RegistryCleanupKind kind, std::span<const RegistryCleanupEntry> entries) {
    CleanupResult result;
    if (entries.empty()) return result;
    if (!elevated()) fail(L"Registry cleanup requires an administrator session.", ERROR_ELEVATION_REQUIRED);
    with_registry_cleanup_backups(true, [&](const fs::path& folder) {
        Text backup = L"\ufeffWindows Registry Editor Version 5.00\r\n\r\n";
        struct Pending {
            const RegistryCleanupEntry& entry;
            RegistryHandle key;
        };
        std::vector<Pending> pending;
        const auto verify = [kind](const RegistryCleanupEntry& entry, HKEY key) {
            std::optional<RegistryCleanupEntry> current;
            if (key) {
                if (kind == RegistryCleanupKind::app_paths) current = inspect_app_path(entry.scope, entry.subkey, key);
                else current = inspect_association(entry.scope, association_class(entry.scope, entry.subkey), key);
            }
            if (!current || current->type != entry.type || current->value != entry.value ||
                !equal(current->executable, entry.executable))
                fail(L"The registry value or its target changed since the scan.", ERROR_REVISION_MISMATCH);
        };
        for (const auto& entry : entries) {
            try {
                (void)registry_cleanup_registration(kind, entry.scope, entry.subkey);
                auto key = open_registry_cleanup_key(entry.scope, entry.subkey, KEY_SET_VALUE);
                verify(entry, key.get());
                append_registry_cleanup_backup(backup, entry);
                pending.push_back({entry, std::move(key)});
            } catch (const Failure& error) {
                result.errors.push_back(entry.registry_path + L": " + error.message);
            }
        }
        if (pending.empty()) return;
        const auto account = account_sid();
        result.backup = save_registry_cleanup_export(kind, folder, backup);
        for (const auto& [entry, key] : pending) {
            Text id;
            try {
                verify(entry, key.get());
                const auto before = registry_key_stamp(key.get());
                id = write_registry_cleanup_record(kind, folder, entry,
                    entry.scope == ProgramScope::user ? View(account) : View{});
                RegistryCleanupTransaction update(key.get(), entry.scope);
                const auto command = registry_default_string(update.key.get());
                if (registry_key_stamp(update.key.get()) != before || !command || command->first != entry.type ||
                    View(command->second).substr(0, command->second.size() - 1) != entry.command ||
                    !missing_local_path(fs::path(entry.executable)))
                    fail(L"The registry value or its target changed since the scan.", ERROR_REVISION_MISMATCH);
                check_registry_cleanup_status(RegDeleteValueW(update.key.get(), L""), L"Remove obsolete registry value");
                if (registry_key_stamp(key.get()) != before)
                    fail(L"The registry entry changed during cleanup.", ERROR_REVISION_MISMATCH);
                update.commit();
                ++result.changed;
                // Use the timestamp of the committed key. A value written by an installer still blocks restoration.
                mark_registry_cleanup_applied(kind, folder, id, registry_key_stamp(key.get()));
            } catch (const Failure& error) {
                auto detail = entry.registry_path + L": " + error.message;
                if (!id.empty()) detail += L" [" + id + L"]";
                result.errors.push_back(std::move(detail));
            }
        }
    });
    if (result.changed && kind == RegistryCleanupKind::file_association)
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return result;
}

namespace {

bool can_restore_registry_entry(const RegistryCleanupChange& change, HKEY key) {
    return key && change.applied_stamp && registry_value_absent(key, L"") &&
           registry_key_stamp(key) == *change.applied_stamp;
}

RegistryHandle open_saved_registry_entry(const RegistryCleanupChange& change, View account, REGSAM access = 0) {
    const auto& entry = change.entry;
    if (entry.scope == ProgramScope::user && !equal(change.account, account))
        return {nullptr, RegCloseKey};
    return open_registry_cleanup_key(entry.scope, entry.subkey, access);
}

} // namespace

RegistryCleanupHistory registry_cleanup_history(RegistryCleanupKind kind, std::stop_token cancellation) {
    RegistryCleanupHistory result;
    with_registry_cleanup_backups(false, [&](const fs::path& folder) {
        if (folder.empty()) return;
        WIN32_FIND_DATAW item{};
        const auto search = FindFirstFileW((folder / (Text(L"*") + registry_cleanup_record_suffix(kind))).c_str(), &item);
        if (search == INVALID_HANDLE_VALUE) {
            const auto code = GetLastError();
            if (!absent(code)) win_fail(L"Find registry cleanup records", code);
            return;
        }
        struct SearchGuard { HANDLE handle; ~SearchGuard() { FindClose(handle); } } guard{search};
        const auto account = account_sid();
        do {
            check_cancelled(cancellation);
            if (item.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
            const auto id = fs::path(item.cFileName).stem().wstring();
            try {
                auto change = read_registry_cleanup_record(kind, folder, id);
                if (change.entry.scope == ProgramScope::user && !equal(change.account, account)) continue;
                change.entry.registration = registry_cleanup_registration(kind, change.entry.scope, change.entry.subkey);
                change.entry.registry_path = registry_cleanup_path(kind, change.entry.scope, change.entry.subkey);
                if (change.state == RegistryCleanupState::removed) {
                    try {
                        const auto key = open_saved_registry_entry(change, account);
                        if (!can_restore_registry_entry(change, key.get())) change.state = RegistryCleanupState::conflict;
                    } catch (const Failure& error) {
                        change.state = RegistryCleanupState::conflict;
                        result.warnings.push_back(id + L": " + error.message);
                    }
                }
                result.entries.push_back(std::move(change));
            } catch (const Failure& error) {
                result.warnings.push_back(id + L": " + error.message);
            }
        } while (FindNextFileW(search, &item));
        if (GetLastError() != ERROR_NO_MORE_FILES) win_fail(L"Read registry cleanup records");
    });
    std::ranges::sort(result.entries, [](const auto& left, const auto& right) {
        if (left.timestamp != right.timestamp) return left.timestamp > right.timestamp;
        return left.id < right.id;
    });
    return result;
}

void restore_registry_entry(RegistryCleanupKind kind, View id) {
    with_registry_cleanup_backups(false, [&](const fs::path& folder) {
        if (folder.empty()) fail(L"Registry cleanup backup does not exist.", ERROR_NOT_FOUND);
        const auto change = read_registry_cleanup_record(kind, folder, id);
        (void)registry_cleanup_registration(kind, change.entry.scope, change.entry.subkey);
        if (change.state == RegistryCleanupState::restored)
            fail(L"Registry cleanup backup has already been restored.", ERROR_ALREADY_EXISTS);
        if (change.state != RegistryCleanupState::removed)
            fail(L"Removal was not confirmed in this backup record.", ERROR_REVISION_MISMATCH);
        const auto key = open_saved_registry_entry(change, account_sid(), KEY_SET_VALUE);
        const auto conflict = [] {
            fail(L"The registry entry changed since cleanup. Restoring would overwrite a newer registration.",
                 ERROR_REVISION_MISMATCH);
        };
        if (!can_restore_registry_entry(change, key.get())) conflict();
        RegistryCleanupTransaction update(key.get(), change.entry.scope);
        if (!can_restore_registry_entry(change, update.key.get())) conflict();
        check_registry_cleanup_status(RegSetValueExW(update.key.get(), nullptr, 0, change.entry.type,
            change.entry.value.data(), static_cast<DWORD>(change.entry.value.size())), L"Restore registry value");
        // The transacted read can predate a competing write. Check committed state after staging our write.
        if (!can_restore_registry_entry(change, key.get())) conflict();
        update.commit();
        if (kind == RegistryCleanupKind::file_association)
            SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        mark_registry_cleanup_restored(kind, folder, id);
    });
}

namespace {

constexpr wchar_t context_handlers[] = L"shellex\\ContextMenuHandlers";

template<class Visit>
void visit_registry_children(HKEY parent, std::stop_token cancellation, Visit visit) {
    wchar_t name[256]{};
    for (DWORD index = 0;; ++index) {
        check_cancelled(cancellation);
        DWORD length = static_cast<DWORD>(std::size(name));
        const auto status = RegEnumKeyExW(parent, index, name, &length, nullptr, nullptr, nullptr, nullptr);
        if (status == ERROR_NO_MORE_ITEMS) return;
        check_registry_cleanup_status(status, L"Enumerate registry subkeys");
        visit(Text(name, length));
    }
}

Text shell_handler_id(HKEY key, const Text& name) {
    const auto stored = registry_default_string(key);
    Text candidate;
    if (stored) candidate = stored->second.substr(0, stored->second.size() - 1);
    if (candidate.empty()) {
        if (!registry_value_absent(key, nullptr) && !stored) return {};
        candidate = name;
    }
    if (!product_code(candidate)) return {};
    GUID clsid{};
    if (FAILED(IIDFromString(candidate.c_str(), &clsid))) return {};
    wchar_t normalized[39]{};
    if (!StringFromGUID2(clsid, normalized, static_cast<int>(std::size(normalized)))) return {};
    return Text(normalized);
}

struct NativeShellServer {
    Text path, value, dll;
    ShellExtensionState state = ShellExtensionState::no_native_server;
};

NativeShellServer native_shell_server(const Text& id) {
    NativeShellServer result;
    const auto class_path = Text(classes_key) + L"\\CLSID\\" + id;
    // Inspect the native Explorer view. Do not instantiate the handler or start its server.
    for (const auto scope : association_scopes) {
        const auto registered = open_registry_cleanup_key(scope, class_path);
        if (!registered) continue;
        const auto access = KEY_QUERY_VALUE | location(scope).view;
        if (open_registry_component(registered.get(), L"TreatAs", access) ||
            open_registry_component(registered.get(), L"AutoTreatAs", access)) {
            result.path = association_path(scope, class_path);
            result.state = ShellExtensionState::unresolved;
            return result;
        }
        const auto server = open_registry_component(registered.get(), L"InprocServer32", access);
        if (!server) continue;
        result.path = association_path(scope, class_path + L"\\InprocServer32");
        result.state = ShellExtensionState::unresolved;
        const auto raw = registry_default_string(server.get());
        if (!raw) return result;
        result.value = raw->second.substr(0, raw->second.size() - 1);
        result.dll = path_argument(result.value);
        if (result.dll.find(L'%') != Text::npos && raw->first == REG_EXPAND_SZ) {
            if (scope == ProgramScope::user) result.dll = expand(result.dll);
            else {
                for (const View variable : {View(L"%SystemRoot%"), View(L"%windir%")}) {
                    if (equal(View(result.dll).substr(0, variable.size()), variable)) {
                        result.dll = known_folder(FOLDERID_Windows) + result.dll.substr(variable.size());
                        break;
                    }
                }
            }
        }
        if (!equal(fs::path(result.dll).extension().native(), L".dll")) return result;
        const auto health = local_file_health(fs::path(result.dll));
        if (health == Health::present) result.state = ShellExtensionState::present;
        else if (health == Health::missing) result.state = ShellExtensionState::missing_dll;
        return result;
    }
    return result;
}

} // namespace

View shell_extension_state(ShellExtensionState state) {
    switch (state) {
    case ShellExtensionState::missing_dll: return L"missing-dll";
    case ShellExtensionState::no_native_server: return L"no-native-server";
    case ShellExtensionState::unresolved: return L"unresolved";
    case ShellExtensionState::present: return L"present";
    }
    return {};
}

ShellExtensionScan scan_shell_extensions(std::stop_token cancellation) {
    ShellExtensionScan result;
    std::map<Text, NativeShellServer, OrdinalLess> servers;
    for (const auto scope : association_scopes) {
        const REGSAM access = KEY_QUERY_VALUE | KEY_ENUMERATE_SUB_KEYS | location(scope).view;
        // A class name and its subkeys are opened separately to avoid following registry links.
        const auto scan_class = [&](HKEY class_key, const Text& file_class) {
            const auto shell = open_registry_component(class_key, L"shellex", access);
            if (!shell) return;
            const auto handlers = open_registry_component(shell.get(), L"ContextMenuHandlers", access);
            if (!handlers) return;
            visit_registry_children(handlers.get(), cancellation, [&](const Text& name) {
                if (!registry_cleanup_name(name)) return;
                ShellExtension item{scope, file_class, name, {},
                    association_path(scope, Text(classes_key) + L"\\" + file_class + L"\\" + context_handlers + L"\\" + name),
                    {}, {}, {}};
                try {
                    const auto key = open_registry_component(handlers.get(), name, access);
                    if (!key) return;
                    item.clsid = shell_handler_id(key.get(), name);
                    if (!item.clsid.empty()) {
                        auto found = servers.find(item.clsid);
                        if (found == servers.end())
                            found = servers.emplace(item.clsid, native_shell_server(item.clsid)).first;
                        item.server_registry_path = found->second.path;
                        item.server_value = found->second.value;
                        item.dll = found->second.dll;
                        item.state = found->second.state;
                    }
                } catch (const Failure& error) {
                    result.warnings.push_back(item.registry_path + L": " + error.message);
                }
                result.entries.push_back(std::move(item));
            });
        };
        try {
            const auto root = open_registry_cleanup_key(scope, classes_key);
            if (!root) continue;
            visit_registry_children(root.get(), cancellation, [&](const Text& name) {
                if (!registry_cleanup_name(name)) return;
                try {
                    const auto key = open_registry_component(root.get(), name, access);
                    if (!key) return;
                    scan_class(key.get(), name);
                    if (equal(name, L"Directory") || equal(name, L"LibraryFolder")) {
                        if (const auto background = open_registry_component(key.get(), L"Background", access))
                            scan_class(background.get(), name + L"\\Background");
                    } else if (equal(name, L"SystemFileAssociations")) {
                        visit_registry_children(key.get(), cancellation, [&](const Text& category) {
                            if (!registry_cleanup_name(category)) return;
                            if (const auto item = open_registry_component(key.get(), category, access))
                                scan_class(item.get(), name + L"\\" + category);
                        });
                    }
                } catch (const Failure& error) {
                    if (error.code == ERROR_CANCELLED) throw;
                    result.warnings.push_back(association_path(scope, Text(classes_key) + L"\\" + name) + L": " + error.message);
                }
            });
        } catch (const Failure& error) {
            if (error.code == ERROR_CANCELLED) throw;
            result.warnings.push_back(association_path(scope, classes_key) + L": " + error.message);
        }
    }
    std::ranges::sort(result.entries, [](const ShellExtension& a, const ShellExtension& b) {
        if (a.state != b.state) return a.state < b.state;
        return OrdinalLess{}(a.registry_path, b.registry_path);
    });
    return result;
}

} // namespace sysinfo

