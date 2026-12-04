#include "inventory.hpp"

#include <shlobj.h>
#include <tlhelp32.h>
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <charconv>
#include <climits>
#include <cwctype>
#include <limits>
#include <memory>
#include <map>
#include <utility>

namespace sysinfo {
namespace {

constexpr const wchar_t* sources[] = {
    L"run-user", L"run-once-user", L"run-machine", L"run-once-machine",
    L"run-machine32", L"run-once-machine32", L"startup-user", L"startup-common",
    L"service", L"task"
};

void correlate(std::vector<Entry>& entries, std::vector<Text>& warnings) {
    std::multimap<View, Entry*, OrdinalLess> targets;
    for (auto& entry : entries)
        if (entry.target.health == Health::present) targets.emplace(entry.target.path, &entry);
    if (targets.empty()) return;
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W process{};
    process.dwSize = sizeof process;
    if (!snapshot || !Process32FirstW(snapshot.get(), &process)) {
        warnings.emplace_back(L"Process snapshot is unavailable.");
        return;
    }
    Text path(32768, L'\0');
    do {
        if (!process.th32ProcessID) continue;
        Handle handle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process.th32ProcessID));
        DWORD length = static_cast<DWORD>(path.size());
        if (!handle || !QueryFullProcessImageNameW(handle.get(), 0, path.data(), &length)) continue;
        const View image(path.data(), length);
        const auto matches = targets.equal_range(image);
        for (auto it = matches.first; it != matches.second; ++it)
            it->second->matching_processes.push_back(process.th32ProcessID);
    } while (Process32NextW(snapshot.get(), &process));
}

void sort_inventory(Inventory& inventory) {
    std::ranges::sort(inventory.entries, [](const Entry& a, const Entry& b) {
        if (a.id.source != b.id.source) return a.id.source < b.id.source;
        return OrdinalLess{}(a.title, b.title);
    });
}

} // namespace

void fail(Text message, DWORD code) { throw Failure{std::move(message), code}; }

void win_fail(Text message, DWORD code) {
    LPWSTR description = nullptr;
    if (FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                       FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0,
                       reinterpret_cast<LPWSTR>(&description), 0, nullptr)) {
        Text detail(description);
        LocalFree(description);
        while (!detail.empty() && iswspace(detail.back())) detail.pop_back();
        message += L" — " + detail;
    }
    fail(std::move(message), code);
}

void check_hresult(HRESULT result, const wchar_t* message) {
    if (FAILED(result)) win_fail(message, static_cast<DWORD>(result));
}

bool equal(View left, View right) {
    return left.size() == right.size() && (left.empty() ||
        CompareStringOrdinal(left.data(), static_cast<int>(left.size()), right.data(),
                             static_cast<int>(right.size()), TRUE) == CSTR_EQUAL);
}

Text source_name(Source source) { return sources[static_cast<size_t>(source)]; }
Text id_text(const Id& id) { return source_name(id.source) + L":" + id.name; }

Source parse_source(View name) {
    for (size_t i = 0; i < std::size(sources); ++i)
        if (name == sources[i]) return static_cast<Source>(i);
    fail(L"Unknown startup source.", ERROR_INVALID_PARAMETER);
}

Id parse_id(View text) {
    const size_t colon = text.find(L':');
    if (colon == View::npos || colon + 1 == text.size() || text.find(L'\0') != View::npos)
        fail(L"Use a SOURCE:NAME ID from list.", ERROR_INVALID_PARAMETER);
    const auto name = text.substr(colon + 1);
    for (size_t i = 0; i < std::size(sources); ++i) {
        if (text.substr(0, colon) != sources[i]) continue;
        const auto source = static_cast<Source>(i);
        if ((source == Source::startup_user || source == Source::startup_common) &&
            (name.find_first_of(L"/\\:") != View::npos || name == L"." || name == L".." ||
             name.back() == L'.' || name.back() == L' '))
            break;
        if (source == Source::service && name.find_first_of(L"/\\") != View::npos) break;
        if (source == Source::task &&
            (name.front() != L'\\' || name.size() < 2 || name.back() == L'\\' ||
             name.find(L'/') != View::npos || name.find(L"\\\\") != View::npos))
            break;
        return {source, Text(name)};
    }
    fail(L"Invalid startup item ID.", ERROR_INVALID_PARAMETER);
}

Text health_name(Health health) {
    switch (health) {
    case Health::present: return L"present";
    case Health::missing: return L"missing";
    default: return L"unknown";
    }
}

Text action_name(Action action) {
    switch (action) {
    case Action::command: return L"edit-command";
    case Action::target: return L"edit-target";
    case Action::enabled: return L"edit-enabled";
    case Action::remove: return L"delete";
    case Action::stop: return L"stop";
    case Action::start_type: return L"edit-start";
    case Action::task_cleanup: return L"task-cleanup";
    }
    fail(L"Invalid change action.");
}

Text review_name(Review review) {
    switch (review) {
    case Review::matches: return L"matches";
    case Review::differs: return L"differs";
    case Review::unavailable: return L"unavailable";
    case Review::superseded: return L"superseded";
    default: return L"unverified";
    }
}

Text format_timestamp(ULONGLONG timestamp, bool local) {
    if (!timestamp) return {};
    const FILETIME time{static_cast<DWORD>(timestamp), static_cast<DWORD>(timestamp >> 32)};
    SYSTEMTIME utc{}, wall{};
    if (!FileTimeToSystemTime(&time, &utc)) return {};
    if (local) {
        if (!SystemTimeToTzSpecificLocalTimeEx(nullptr, &utc, &wall)) return {};
    } else {
        wall = utc;
    }
    wchar_t text[32]{};
    swprintf_s(text, local ? L"%04u-%02u-%02u %02u:%02u:%02u" : L"%04u-%02u-%02uT%02u:%02u:%02uZ",
               unsigned(wall.wYear), unsigned(wall.wMonth), unsigned(wall.wDay), unsigned(wall.wHour),
               unsigned(wall.wMinute), unsigned(wall.wSecond));
    return text;
}

Text number(DWORD value) { return std::to_wstring(value); }

DWORD to_number(View value) {
    DWORD result = 0;
    if (value.empty()) fail(L"Invalid number in saved configuration.");
    for (auto ch : value) {
        if (ch < L'0' || ch > L'9' || result > (MAXDWORD - DWORD(ch - L'0')) / 10)
            fail(L"Invalid number in saved configuration.");
        result = result * 10 + DWORD(ch - L'0');
    }
    return result;
}

bool absent(DWORD error) { return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND; }

Text expand(View value) {
    const Text original(value);
    if (value.find(L'%') == View::npos) return original;
    const DWORD required = ExpandEnvironmentStringsW(original.c_str(), nullptr, 0);
    if (!required || required > 32768) return original;
    Text expanded(required, L'\0');
    const DWORD written = ExpandEnvironmentStringsW(original.c_str(), expanded.data(), required);
    if (!written || written > required) return original;
    expanded.resize(written - 1);
    return expanded;
}

Text known_folder(const GUID& folder) {
    PWSTR value = nullptr;
    check_hresult(SHGetKnownFolderPath(folder, KF_FLAG_DONT_VERIFY, nullptr, &value),
                  L"Find Windows known folder");
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(value, CoTaskMemFree);
    return Text(path.get());
}

Text path_argument(View value) {
    if (value.size() >= 2 && value.front() == L'"' && value.back() == L'"')
        value = value.substr(1, value.size() - 2);
    return Text(value);
}

Text absolute_target(View value) {
    auto path = path_argument(value);
    if (path.size() < 4 || path.size() > 259 || path[1] != L':' || path[2] != L'\\' ||
        !((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z')) ||
        path.find_first_of(L"\"<>|*?") != Text::npos || path.find(L':', 2) != Text::npos ||
        std::ranges::any_of(path, [](wchar_t c) { return c < L' '; }))
        fail(L"Use --target with an absolute local file path of at most 259 characters.", ERROR_INVALID_PARAMETER);
    return path;
}

Target check_path(View candidate) {
    Target result{expand(path_argument(candidate))};
    if (result.path.size() >= 3 && result.path[1] == L':' && (result.path[2] == L'/' || result.path[2] == L'\\'))
        std::replace(result.path.begin(), result.path.end(), L'/', L'\\');
    result.health = local_file_health(fs::path(result.path));
    return result;
}

Target check_command(View command) {
    auto begin = command.find_first_not_of(L" \t");
    if (begin == View::npos) return {};
    command.remove_prefix(begin);
    if (command.front() == L'"') {
        const auto end = command.find(L'"', 1);
        if (end == View::npos || (end + 1 < command.size() && !iswspace(command[end + 1]))) return {};
        return check_path(command.substr(1, end - 1));
    }

    // CreateProcess can try several executable prefixes when the path is unquoted.
    const auto end = command.find_first_of(L" \t");
    const auto first = command.substr(0, end);
    const auto extension = fs::path(first).extension().wstring();
    if (extension.empty()) return Target{Text(first)};
    auto result = check_path(first);
    // An unquoted token ending in .exe can still be a directory in a longer path.
    if (end != View::npos && result.health == Health::missing) result.health = Health::unknown;
    return result;
}

Health local_file_health(const fs::path& path) {
    const auto& value = path.native();
    if (value.size() < 4 || value[1] != L':' || value[2] != L'\\' ||
        value.find_first_of(L"\"%*?<>|/") != Text::npos || value.find(L':', 2) != Text::npos ||
        std::ranges::any_of(value, [](wchar_t ch) { return ch < L' '; }))
        return Health::unknown;
    auto current = path.root_path();
    if (GetDriveTypeW(current.c_str()) != DRIVE_FIXED) return Health::unknown;
    const auto relative = path.relative_path();
    for (const auto& component : relative) {
        const auto& name = component.native();
        if (name.empty() || name.back() == L'.' || name.back() == L' ') return Health::unknown;
    }
    // Walk parents first to avoid probing unavailable junctions, mounts or cloud placeholders.
    for (const auto& component : relative) {
        current /= component;
        const DWORD attributes = GetFileAttributesW((L"\\\\?\\" + current.wstring()).c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES)
            return absent(GetLastError()) ? Health::missing : Health::unknown;
        if (attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE)) return Health::unknown;
        if (current == path) return attributes & FILE_ATTRIBUTE_DIRECTORY ? Health::unknown : Health::present;
        if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) return Health::unknown;
    }
    return Health::unknown;
}

bool missing_local_path(const fs::path& path) {
    return local_file_health(path) == Health::missing;
}

Text pack_bytes(const void* data, size_t size) {
    Text packed(1 + (size + 1) / 2, L'\0');
    packed[0] = static_cast<wchar_t>(size % 2);
    if (size) memcpy(packed.data() + 1, data, size);
    return packed;
}

std::vector<BYTE> unpack_bytes(View data) {
    if (data.empty() || data[0] > 1 || (data.size() == 1 && data[0]))
        fail(L"Invalid saved binary data.");
    std::vector<BYTE> bytes((data.size() - 1) * 2 - data[0]);
    if (!bytes.empty()) memcpy(bytes.data(), data.data() + 1, bytes.size());
    return bytes;
}

Text read_bytes(const fs::path& file, DWORD limit) {
    Handle handle(CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!handle) win_fail(L"Read " + file.wstring());
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle.get(), &info)) win_fail(L"Inspect " + file.wstring());
    if (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        fail(L"Expected an ordinary file: " + file.wstring());
    if (info.nFileSizeHigh || info.nFileSizeLow > limit) fail(L"File is too large: " + file.wstring(), ERROR_FILE_TOO_LARGE);
    Text packed(1 + (static_cast<size_t>(info.nFileSizeLow) + 1) / 2, L'\0');
    packed[0] = static_cast<wchar_t>(info.nFileSizeLow % 2);
    DWORD read = 0;
    if (!ReadFile(handle.get(), packed.data() + 1, info.nFileSizeLow, &read, nullptr))
        win_fail(L"Read " + file.wstring());
    if (read != info.nFileSizeLow) fail(L"File changed while reading: " + file.wstring(), ERROR_HANDLE_EOF);
    return packed;
}

void write_new(const fs::path& file, View data) {
    const auto bytes = unpack_bytes(data);
    if (bytes.size() > MAXDWORD) fail(L"File is too large: " + file.wstring(), ERROR_FILE_TOO_LARGE);
    const auto target = fs::absolute(file).wstring();
    const auto name_bytes = target.size() * sizeof(wchar_t);
    const auto rename_bytes = offsetof(FILE_RENAME_INFO, FileName) + name_bytes + sizeof(wchar_t);
    std::vector<BYTE> rename_data(rename_bytes);
    auto& rename = *reinterpret_cast<FILE_RENAME_INFO*>(rename_data.data());
    rename.FileNameLength = static_cast<DWORD>(name_bytes);
    memcpy(rename.FileName, target.c_str(), name_bytes + sizeof(wchar_t));

    static std::atomic<unsigned> sequence{};
    const auto stage = file.parent_path() / (L".fw3-" + number(GetCurrentProcessId()) + L"-" +
        std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(++sequence) + L".tmp");
    Handle handle(CreateFileW(stage.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!handle) win_fail(L"Create " + file.wstring());
    const auto discard = [&] {
        FILE_DISPOSITION_INFO disposition{TRUE};
        SetFileInformationByHandle(handle.get(), FileDispositionInfo, &disposition, sizeof disposition);
    };
    DWORD written = 0;
    const BOOL wrote = bytes.empty() || WriteFile(handle.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
    if (!wrote || written != bytes.size() || !FlushFileBuffers(handle.get())) {
        const auto error = wrote && written != bytes.size() ? ERROR_WRITE_FAULT : GetLastError();
        discard();
        win_fail(L"Write " + file.wstring(), error);
    }
    if (!SetFileInformationByHandle(handle.get(), FileRenameInfo, &rename, static_cast<DWORD>(rename_bytes))) {
        const auto error = GetLastError();
        discard();
        win_fail(L"Commit " + file.wstring(), error);
    }
}

const Provider& provider(Source source) {
    if (source == Source::service) return service_provider;
    if (source == Source::task) return task_provider;
    if (source == Source::startup_user || source == Source::startup_common) return startup_provider;
    return registry_provider;
}

Inventory scan(std::optional<Source> source, bool processes) {
    return scan_sources(source ? std::span<const Source>(&*source, 1) : std::span<const Source>{}, processes);
}

Inventory scan_sources(std::span<const Source> requested, bool processes) {
    Inventory result;
    for (size_t i = 0; i < std::size(sources); ++i) {
        const auto selected = static_cast<Source>(i);
        if (!requested.empty() && std::ranges::find(requested, selected) == requested.end()) continue;
        try {
            provider(selected).list(selected, result);
        } catch (const Failure& error) {
            result.warnings.push_back(source_name(selected) + L": " + error.message);
        }
    }
    sort_inventory(result);
    if (processes) correlate(result.entries, result.warnings);
    return result;
}

Inventory scan_service_inventory(bool include_all, bool processes) {
    Inventory result;
    try { list_services_with_details(result, include_all); }
    catch (const Failure& error) { result.warnings.push_back(source_name(Source::service) + L": " + error.message); }
    sort_inventory(result);
    if (processes) correlate(result.entries, result.warnings);
    return result;
}

Entry inspect(const Id& id, bool processes) {
    if (!processes) return provider(id.source).inspect(id);
    std::vector<Entry> result{provider(id.source).inspect(id)};
    std::vector<Text> warnings;
    correlate(result, warnings);
    if (!warnings.empty()) fail(warnings.front(), ERROR_GEN_FAILURE);
    return std::move(result.front());
}

} // namespace sysinfo

