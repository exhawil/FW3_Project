#include "proxy_journal.hpp"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>

namespace fw3::guard {
namespace {

constexpr std::array<char, 8> magic{'F', 'W', '3', 'P', 'R', 'O', 'X', '1'};
constexpr std::uint32_t maxTextLength = 32767;

bool write_config(std::ostream& file, const WindowsProxy& config) {
    const auto flags = static_cast<std::uint32_t>(config.flags);
    file.write(reinterpret_cast<const char*>(&flags), sizeof(flags));
    for (const auto* text : {&config.proxyServer, &config.proxyBypass, &config.autoConfigUrl}) {
        if (text->size() > maxTextLength || text->find(L'\0') != text->npos) return false;
        const auto length = static_cast<std::uint32_t>(text->size());
        file.write(reinterpret_cast<const char*>(&length), sizeof(length));
        file.write(reinterpret_cast<const char*>(text->data()), length * sizeof(wchar_t));
    }
    return static_cast<bool>(file);
}

bool read_config(std::istream& file, WindowsProxy& config) {
    std::uint32_t flags = 0;
    if (!file.read(reinterpret_cast<char*>(&flags), sizeof(flags))) return false;
    config.flags = flags;
    for (auto* text : {&config.proxyServer, &config.proxyBypass, &config.autoConfigUrl}) {
        std::uint32_t length = 0;
        if (!file.read(reinterpret_cast<char*>(&length), sizeof(length)) || length > maxTextLength) return false;
        text->resize(length);
        if (!file.read(reinterpret_cast<char*>(text->data()), length * sizeof(wchar_t)) ||
            text->find(L'\0') != text->npos) return false;
    }
    return true;
}

bool guard_url(std::wstring_view url) {
    constexpr std::wstring_view prefix = L"http://127.0.0.1:";
    constexpr std::wstring_view suffix = L"/fw3guard.pac";
    if (!url.starts_with(prefix) || !url.ends_with(suffix) ||
        url.size() <= prefix.size() + suffix.size()) return false;
    const auto port = url.substr(prefix.size(), url.size() - prefix.size() - suffix.size());
    unsigned value = 0;
    if (port.size() > 5) return false;
    for (const auto c : port) {
        if (c < L'0' || c > L'9') return false;
        value = value * 10 + (c - L'0');
    }
    return value > 0 && value <= 65535;
}

} // namespace

std::filesystem::path guard_data_path() {
    PWSTR documents = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &documents))) return {};
    const std::filesystem::path path(documents);
    CoTaskMemFree(documents);
    return path / L"FW3 Data" / L"FW3 Guard";
}

std::optional<ProxyJournal> read_proxy_journal(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    ProxyJournal journal;
    std::array<char, magic.size()> header{};
    if (!file.read(header.data(), header.size()) || header != magic ||
        !read_config(file, journal.previous) || !read_config(file, journal.installed) ||
        file.peek() != std::char_traits<char>::eof() || !guard_url(journal.installed.autoConfigUrl) ||
        !journal.installed.has_auto_config()) return std::nullopt;
    return journal;
}

bool save_proxy_journal(const std::filesystem::path& path, const ProxyJournal& journal) {
    if (!guard_url(journal.installed.autoConfigUrl) || !journal.installed.has_auto_config()) return false;
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) return false;
    auto pending = path;
    pending += L".pending";
    std::ofstream file(pending, std::ios::binary | std::ios::trunc);
    file.write(magic.data(), magic.size());
    const bool valid = write_config(file, journal.previous) && write_config(file, journal.installed);
    file.close();
    bool flushed = false;
    if (valid && file) {
        const auto handle = CreateFileW(pending.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle != INVALID_HANDLE_VALUE) {
            flushed = FlushFileBuffers(handle) != FALSE;
            CloseHandle(handle);
        }
    }
    if (flushed && MoveFileExW(pending.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return true;
    }
    std::filesystem::remove(pending, error);
    return false;
}

} // namespace fw3::guard
