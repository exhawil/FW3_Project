#pragma once

#include "inventory.hpp"
#include <array>
#include <stop_token>

namespace sysinfo {

inline constexpr size_t startup_source_count = static_cast<size_t>(Source::task) + 1;

struct StartupBaseline {
    ULONGLONG captured = 0;
    std::array<bool, startup_source_count> complete{};
    std::vector<Entry> entries;
    std::vector<Text> warnings;
};

enum class StartupDifferenceKind { added, removed, changed };

struct StartupDifference {
    StartupDifferenceKind kind;
    const Entry* before;
    const Entry* after;
};

StartupBaseline capture_startup(std::stop_token cancellation = {});
StartupBaseline load_startup_baseline(const fs::path& file);
void save_startup_baseline(const StartupBaseline& snapshot, const fs::path& file);
void save_default_startup_baseline(const StartupBaseline& snapshot);
fs::path default_startup_baseline();
std::vector<StartupDifference> compare_startup(const StartupBaseline& baseline, const StartupBaseline& current);
View startup_difference_kind(StartupDifferenceKind kind);

} // namespace sysinfo
