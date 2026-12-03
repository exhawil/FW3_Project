#include "associations.hpp"
#include "extensions.hpp"
#include "command_line.h"

namespace imageview {
namespace {
constexpr wchar_t appName[] = L"FW3 ImageView";
constexpr wchar_t registered[] = L"Software\\RegisteredApplications";
constexpr wchar_t classes[] = L"Software\\Classes\\";
constexpr wchar_t appKey[] = L"Software\\FW3ImageView";
constexpr wchar_t capabilities[] = L"Software\\FW3ImageView\\Capabilities";
constexpr wchar_t imageId[] = L"FW3ImageView.Image";
constexpr wchar_t archiveId[] = L"FW3ImageView.Archive";

struct Key {
    HKEY value = nullptr;
    ~Key() { if (value) RegCloseKey(value); }
};

void check(LSTATUS result) {
    if (result != ERROR_SUCCESS) throw Error{L"Windows 파일 연결 설정을 변경할 수 없습니다."};
}
void check_delete(LSTATUS result) {
    if (result != ERROR_FILE_NOT_FOUND && result != ERROR_PATH_NOT_FOUND) check(result);
}
void text(HKEY root, const std::wstring& subkey, const wchar_t* name, const std::wstring& value) {
    Key key;
    check(RegCreateKeyExW(root, subkey.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key.value, nullptr));
    check(RegSetValueExW(key.value, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                         static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))));
}
std::wstring open_with(std::wstring_view extension) {
    return std::wstring(classes) + std::wstring(extension) + L"\\OpenWithProgids";
}
std::wstring open_command(const fs::path& executable) {
    return quote_argument(executable.native()) + L" \"%1\"";
}
void candidate(HKEY root, std::wstring_view extension, const wchar_t* id) {
    Key key;
    const auto path = open_with(extension);
    check(RegCreateKeyExW(root, path.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key.value, nullptr));
    check(RegSetValueExW(key.value, id, 0, REG_NONE, nullptr, 0));
}
void erase_value(HKEY root, const std::wstring& key, const wchar_t* value) {
    check_delete(RegDeleteKeyValueW(root, key.c_str(), value));
}
void erase_empty(HKEY root, const std::wstring& path) {
    Key key;
    if (RegOpenKeyExW(root, path.c_str(), 0, KEY_QUERY_VALUE, &key.value) != ERROR_SUCCESS) return;
    DWORD children = 0, values = 0;
    if (RegQueryInfoKeyW(key.value, nullptr, nullptr, nullptr, &children, nullptr, nullptr,
                        &values, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS && !children && !values)
        RegDeleteKeyW(root, path.c_str());
}
void erase_candidate(HKEY root, std::wstring_view extension, const wchar_t* id) {
    erase_value(root, open_with(extension), id);
    erase_empty(root, open_with(extension));
    erase_empty(root, std::wstring(classes) + std::wstring(extension));
}
void add_type(HKEY user, const wchar_t* id, const wchar_t* description,
              const std::wstring& command, const std::wstring& icon) {
    const auto key = std::wstring(classes) + id;
    text(user, key, nullptr, description);
    text(user, key + L"\\DefaultIcon", nullptr, icon);
    text(user, key + L"\\shell\\open\\command", nullptr, command);
}
}

fs::path viewer_executable(bool sibling) {
    std::wstring path(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) throw Error{L"FW3 ImageView 실행 파일을 찾을 수 없습니다."};
    path.resize(length);
    const fs::path current(path);
    const bool console = _wcsicmp(current.filename().c_str(), L"fw3image.exe") == 0;
    const auto executable = sibling || console ? current.parent_path() / L"FW3ImageView.exe" : current;
    if (GetFileAttributesW(long_path(executable).c_str()) == INVALID_FILE_ATTRIBUTES)
        throw Error{L"FW3 ImageView 실행 파일을 찾을 수 없습니다."};
    return executable;
}

void register_associations(HKEY user, const fs::path& executable) {
    const auto command = open_command(executable);
    const auto icon = quote_argument(executable.native()) + L",0";
    add_type(user, imageId, L"FW3 ImageView 이미지", command, icon);
    add_type(user, archiveId, L"FW3 ImageView 압축 파일", command, icon);
    text(user, capabilities, L"ApplicationName", appName);
    text(user, capabilities, L"ApplicationDescription", L"이미지와 압축 파일을 여는 FW3 이미지 뷰어");
    text(user, capabilities, L"ApplicationIcon", icon);
    const auto mappings = std::wstring(capabilities) + L"\\FileAssociations";
    for (const auto extension : imageExtensions) {
        text(user, mappings, extension.data(), imageId);
        candidate(user, extension, imageId);
    }
    for (const auto extension : archiveExtensions) {
        text(user, mappings, extension.data(), archiveId);
        candidate(user, extension, archiveId);
    }
    // Windows sees only .001, not the compound suffix .zip.001 or .7z.001.
    candidate(user, L".001", archiveId);
    text(user, registered, appName, capabilities);
}
void unregister_associations(HKEY user) {
    erase_value(user, registered, appName);
    for (const auto extension : imageExtensions) erase_candidate(user, extension, imageId);
    for (const auto extension : archiveExtensions) erase_candidate(user, extension, archiveId);
    erase_candidate(user, L".001", archiveId);
    check_delete(RegDeleteTreeW(user, (std::wstring(classes) + imageId).c_str()));
    check_delete(RegDeleteTreeW(user, (std::wstring(classes) + archiveId).c_str()));
    check_delete(RegDeleteTreeW(user, capabilities));
    erase_empty(user, appKey);
}
bool has_associations(HKEY user) noexcept {
    return RegGetValueW(user, registered, appName, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}
bool has_installed_associations(const fs::path& executable) {
    if (!has_associations(HKEY_LOCAL_MACHINE)) return false;
    const auto expected = open_command(executable);
    const auto key = std::wstring(classes) + imageId + L"\\shell\\open\\command";
    std::wstring command(expected.size() + 1, L'\0');
    DWORD bytes = static_cast<DWORD>(command.size() * sizeof(wchar_t));
    return RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, command.data(), &bytes)
        == ERROR_SUCCESS && _wcsicmp(command.c_str(), expected.c_str()) == 0;
}
}
