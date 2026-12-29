#pragma once

#include "docedit.hpp"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace docedit {

struct BackupInfo {
    fs::path copy;
    fs::path original;
    std::wstring name;
    FILETIME updated{};
    bool edited{};
    bool available = true;
    std::optional<FileStamp> originalStamp;
};

struct BackupJob {
    BackupInfo info;
    std::string text;
    bool baseline{};
    uint64_t revision{};
};

struct BackupResult {
    BackupInfo info;
    bool saved{};
    uint64_t revision{};
};

fs::path new_backup_path();
fs::path named_backup_path(const fs::path& original);
std::vector<BackupInfo> read_history();
BackupJob read_backup(const fs::path& copy);
std::optional<BackupInfo> delete_backup(const fs::path& copy);

class BackupWriter {
public:
    void submit(HWND window, UINT message, BackupJob job);
    std::vector<BackupResult> take_results();
    // For recovery workers only. The UI must remain responsive while writing.
    void wait_for_copy(const fs::path& copy);
    void finish();

private:
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::condition_variable settled_;
    const fs::path* writing_{}; // Active job's path, accessed only under mutex_.
    std::deque<BackupJob> pending_;
    std::vector<BackupResult> results_;
    std::jthread worker_;

    void run(std::stop_token stop, HWND window, UINT message);
};

} // namespace docedit
