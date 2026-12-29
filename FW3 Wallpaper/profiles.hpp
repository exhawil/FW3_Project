#pragma once
#include "preferences_file.hpp"
#include <algorithm>
#include <vector>

namespace profiles {
enum class Action : unsigned { save, load, rename, erase };
inline constexpr unsigned message = 0x46573350;
struct Request {
    Action action{};
    wchar_t name[49]{}, replacement[49]{};
};
inline bool valid(std::wstring_view name) {
    return !name.empty() && name.size() < 49 && name.front() != L' ' && name.back() != L' ' &&
        name.find_first_of(L"<>:\"/\\|?*") == name.npos &&
        std::none_of(name.begin(), name.end(), [](wchar_t c) { return c < 32; });
}
inline std::filesystem::path folder() {
    auto root = preferences_path();
    return root.empty() ? root : root.parent_path() / L"Profiles";
}
inline std::vector<std::wstring> names(std::error_code& error) {
    std::vector<std::wstring> result;
    const auto dir = folder();
    if (dir.empty()) { error = std::make_error_code(std::errc::io_error); return result; }
    std::filesystem::directory_iterator it(dir, error), end;
    if (error == std::errc::no_such_file_or_directory) error.clear();
    for (; !error && it != end; it.increment(error)) {
        const auto& path = it->path();
        auto stem = path.stem().wstring();
        if (path.extension() == L".ini" && stem.starts_with(L"layout-") && it->is_regular_file(error))
            result.push_back(stem.substr(7));
    }
    std::sort(result.begin(), result.end());
    return result;
}
inline DWORD execute(const Request& req, WidgetLayout& layout, std::wstring& monitor) {
    if (req.name[48] || req.replacement[48] || !valid(req.name)) return ERROR_INVALID_NAME;
    const auto dir = folder();
    if (dir.empty()) return ERROR_PATH_NOT_FOUND;
    const auto pathFor = [&](const wchar_t* name) { return dir / (std::wstring(L"layout-") + name + L".ini"); };
    const auto path = pathFor(req.name);
    switch (req.action) {
    case Action::save: {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        if (ec) return ec.value();
        const auto tmp = dir / L"writing.tmp";
        const auto data = L"\xfeff[Profile]\r\nLayout=" + std::to_wstring(layout.packed()) + L"\r\nMonitor=" + monitor + L"\r\n";
        HANDLE file = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return GetLastError();
        DWORD written{}, bytes = static_cast<DWORD>(data.size() * sizeof(wchar_t));
        DWORD error = WriteFile(file, data.data(), bytes, &written, nullptr) ? ERROR_SUCCESS : GetLastError();
        if (written != bytes && !error) error = ERROR_WRITE_FAULT;
        CloseHandle(file);
        if (!error && !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) error = GetLastError();
        if (error) DeleteFileW(tmp.c_str());
        return error;
    }
    case Action::load: {
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return GetLastError();
        if (!WidgetLayout::unpack(GetPrivateProfileIntW(L"Profile", L"Layout", -1, path.c_str()), layout))
            return ERROR_INVALID_DATA;
        wchar_t id[513]{};
        auto count = GetPrivateProfileStringW(L"Profile", L"Monitor", L"", id, ARRAYSIZE(id), path.c_str());
        if (count == ARRAYSIZE(id) - 1) return ERROR_INVALID_DATA;
        monitor = id;
        return ERROR_SUCCESS;
    }
    case Action::erase: return DeleteFileW(path.c_str()) ? ERROR_SUCCESS : GetLastError();
    case Action::rename:
        if (!valid(req.replacement)) return ERROR_INVALID_NAME;
        return MoveFileW(path.c_str(), pathFor(req.replacement).c_str()) ? ERROR_SUCCESS : GetLastError();
    }
    return ERROR_INVALID_PARAMETER;
}
inline DWORD send(HWND window, const Request& req) {
    COPYDATASTRUCT packet{message, sizeof(req), const_cast<Request*>(&req)};
    DWORD_PTR result{};
    if (!window || !SendMessageTimeoutW(window, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&packet),
            SMTO_ABORTIFHUNG | SMTO_BLOCK, 5000, &result)) return ERROR_TIMEOUT;
    return result ? static_cast<DWORD>(result - 1) : ERROR_NOT_SUPPORTED;
}
}
