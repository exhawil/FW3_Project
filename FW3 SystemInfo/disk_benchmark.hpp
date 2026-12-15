#pragma once

#include "inventory.hpp"
#include <atomic>
#include <array>
#include <stop_token>

namespace sysinfo {

inline constexpr unsigned default_disk_benchmark_mib = 256;
inline constexpr unsigned disk_benchmark_sizes[]{64, 256, 1024};
inline constexpr unsigned disk_benchmark_profiles = 3;
struct DiskTransfer {
    ULONGLONG bytes;
    DWORD block_bytes;
    double write_seconds, read_seconds;
    double write_mb_s() const { return static_cast<double>(bytes) / 1000000 / write_seconds; }
    double read_mb_s() const { return static_cast<double>(bytes) / 1000000 / read_seconds; }
    double write_iops() const { return static_cast<double>(bytes / block_bytes) / write_seconds; }
    double read_iops() const { return static_cast<double>(bytes / block_bytes) / read_seconds; }
};
struct DiskBenchmarkResult {
    fs::path volume;
    std::array<DiskTransfer, disk_benchmark_profiles> transfers;
};

fs::path default_benchmark_folder();
DiskBenchmarkResult benchmark_disk(const fs::path& folder, unsigned mib,
                                   std::stop_token stop = {}, std::atomic<unsigned>* progress = nullptr);

} // namespace sysinfo
