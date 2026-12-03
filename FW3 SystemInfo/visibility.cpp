#include "inventory.hpp"
#include "Fw3Data.hpp"

#include <algorithm>
#include <iomanip>
#include <sstream>

namespace sysinfo {
namespace {

constexpr wchar_t directory_name[] = L"FW3 SystemInfo";
constexpr wchar_t file_name[] = L"HiddenItems";
constexpr wchar_t header[] = L"FW3 Hidden Items 1";
constexpr DWORD max_bytes = 4 * 1024 * 1024;

} // namespace

std::vector<HiddenItem> hidden_items() {
    const auto folder = fw3::data::directory(directory_name);
    if (folder.empty()) fail(L"Could not find the Documents folder.", ERROR_PATH_NOT_FOUND);
    const auto file = folder / (Text(file_name) + L".bin");
    const Handle input_file(CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                       nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!input_file) {
        if (absent(GetLastError())) return {};
        win_fail(L"Open hidden items");
    }
    FILE_ATTRIBUTE_TAG_INFO attributes{};
    LARGE_INTEGER size{};
    if (!GetFileInformationByHandleEx(input_file.get(), FileAttributeTagInfo, &attributes, sizeof(attributes)) ||
        (attributes.FileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        !GetFileSizeEx(input_file.get(), &size) || size.QuadPart < 0 || size.QuadPart > max_bytes || size.QuadPart % sizeof(wchar_t))
        fail(L"Cannot read the hidden items file.", ERROR_INVALID_DATA);
    const auto bytes = static_cast<DWORD>(size.QuadPart);
    Text raw(bytes / sizeof(wchar_t), L'\0');
    DWORD received = 0;
    if (!ReadFile(input_file.get(), raw.data(), bytes, &received, nullptr) || received != bytes)
        fail(L"Cannot read the hidden items file.", ERROR_READ_FAULT);
    std::wistringstream input(std::move(raw));
    Text version;
    if (!std::getline(input, version) || version != header)
        fail(L"Unknown hidden items file format.", ERROR_INVALID_DATA);
    std::vector<HiddenItem> result;
    while (input >> std::ws && !input.eof()) {
        HiddenItem item;
        if (!(input >> item.timestamp >> std::quoted(item.id) >> std::quoted(item.name)) ||
            item.id.empty() || item.id.find(L'\0') != Text::npos || item.name.find(L'\0') != Text::npos)
            fail(L"Invalid hidden item record.", ERROR_INVALID_DATA);
        result.push_back(std::move(item));
    }
    return result;
}

std::vector<HiddenItem> set_items_hidden(std::span<const HiddenItem> items, bool hidden) {
    for (const auto& item : items)
        if (item.id.empty() || item.id.find(L'\0') != Text::npos || item.name.find(L'\0') != Text::npos)
            fail(L"Invalid hidden item ID or name.", ERROR_INVALID_PARAMETER);
    const auto folder = fw3::data::directory(directory_name);
    if (folder.empty()) fail(L"Could not find the Documents folder.", ERROR_PATH_NOT_FOUND);
    std::error_code error;
    fs::create_directories(folder, error);
    if (error) fail(L"Open the hidden items folder.", error.value());
    const auto lock_path = folder / L"HiddenItems.lock";
    const Handle lock(CreateFileW(lock_path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 nullptr, OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!lock) win_fail(L"Open the hidden items lock");
    OVERLAPPED range{};
    if (!LockFileEx(lock.get(), LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &range))
        win_fail(L"Lock the hidden items file");
    auto result = hidden_items();
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    bool changed = false;
    for (const auto& item : items) {
        const auto found = std::ranges::find_if(result, [&](const HiddenItem& record) { return equal(record.id, item.id); });
        if (hidden != (found == result.end())) continue;
        if (hidden) result.push_back({item.id, item.name, filetime_value(now)});
        else result.erase(found);
        changed = true;
    }
    if (!changed) return result;
    std::wostringstream output;
    output << header << L'\n';
    for (const auto& item : result)
        output << item.timestamp << L' ' << std::quoted(item.id) << L' ' << std::quoted(item.name) << L'\n';
    const auto raw = std::move(output).str();
    const auto bytes = raw.size() * sizeof(wchar_t);
    if (bytes > max_bytes) fail(L"The hidden items file is full.", ERROR_FILE_TOO_LARGE);
    if (!fw3::data::write(directory_name, file_name, raw.data(), static_cast<DWORD>(bytes)))
        fail(L"Could not save hidden items.", ERROR_WRITE_FAULT);
    return result;
}

std::vector<HiddenItem> set_item_hidden(View id, View name, bool hidden) {
    const HiddenItem item{Text(id), Text(name)};
    return set_items_hidden(std::span(&item, 1), hidden);
}

} // namespace sysinfo
