#pragma once

#include <windows.h>
#include <filesystem>
#include <stop_token>
#include <vector>

namespace fw3::text {

using RecentFiles = std::vector<std::filesystem::path>;
RecentFiles read_recent_files();
RecentFiles remember_recent_file(const std::filesystem::path& path);
std::filesystem::path archive_file(const std::filesystem::path& path);

struct HistoryEntry {
    std::filesystem::path source, copy;
    FILETIME saved{};
};
using HistoryEntries = std::vector<HistoryEntry>;
HistoryEntries history_details(RecentFiles files, std::stop_token stop);
HistoryEntries read_archive_entries(std::stop_token stop = {});

} // namespace fw3::text
