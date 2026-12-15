#include "disk_benchmark.hpp"

#include <algorithm>
#include <bcrypt.h>
#include <chrono>
#include <memory>
#include <numeric>
#include <random>

namespace sysinfo {
namespace {

constexpr DWORD block = 1024 * 1024;
using Clock = std::chrono::steady_clock;

void check_stop(std::stop_token token) {
    if (token.stop_requested()) fail(L"Disk benchmark cancelled.", ERROR_CANCELLED);
}

void verify_path(HANDLE handle, View expected) {
    Text actual(expected.size() + 2, L'\0');
    const auto chars = GetFinalPathNameByHandleW(handle, actual.data(), static_cast<DWORD>(actual.size()), 0);
    if (!chars || chars >= actual.size() || !equal(View(actual.data(), chars), expected))
        fail(L"Use a local folder without a redirected or aliased path.", ERROR_NOT_SUPPORTED);
}

} // namespace

fs::path default_benchmark_folder() {
    wchar_t path[32768]{};
    const auto length = GetTempPathW(static_cast<DWORD>(std::size(path)), path);
    if (!length || length >= std::size(path)) win_fail(L"Find temporary folder");
    return fs::path(Text(path, length));
}

DiskBenchmarkResult benchmark_disk(const fs::path& folder, unsigned mib,
                                   std::stop_token stop, std::atomic<unsigned>* progress) {
    if (std::ranges::find(disk_benchmark_sizes, mib) == std::end(disk_benchmark_sizes))
        fail(L"Use a test size of 64, 256 or 1024 MiB.", ERROR_INVALID_PARAMETER);
    check_stop(stop);
    auto path = folder.native();
    std::replace(path.begin(), path.end(), L'/', L'\\');
    if (path.size() < 3 || path[1] != L':' || path[2] != L'\\' ||
        path.find(L':', 2) != Text::npos || path.find_first_of(L"\"*?<>|") != Text::npos ||
        std::ranges::any_of(path, [](wchar_t ch) { return ch < L' '; }))
        fail(L"Use an absolute local folder.", ERROR_INVALID_PARAMETER);
    while (path.size() > 3 && path.back() == L'\\') path.pop_back();
    const auto root_type = GetDriveTypeW(path.substr(0, 3).c_str());
    if (root_type != DRIVE_FIXED && root_type != DRIVE_REMOVABLE)
        fail(L"Select a local fixed or removable drive.", ERROR_NOT_SUPPORTED);
    const Text directory = L"\\\\?\\" + path;
    const Handle parent(CreateFileW(directory.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!parent) win_fail(L"Open benchmark folder");
    verify_path(parent.get(), directory);
    FILE_ATTRIBUTE_TAG_INFO directory_info{};
    if (!GetFileInformationByHandleEx(parent.get(), FileAttributeTagInfo, &directory_info, sizeof directory_info))
        win_fail(L"Read benchmark folder attributes");
    if (!(directory_info.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (directory_info.FileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE)))
        fail(L"Select an ordinary local folder.", ERROR_NOT_SUPPORTED);

    wchar_t volume[32768]{};
    if (!GetVolumePathNameW(path.c_str(), volume, static_cast<DWORD>(std::size(volume))))
        win_fail(L"Identify benchmark volume");
    ULARGE_INTEGER available{};
    if (!GetDiskFreeSpaceExW(directory.c_str(), &available, nullptr, nullptr)) win_fail(L"Check available disk space");
    const ULONGLONG bytes = static_cast<ULONGLONG>(mib) * block;
    if (available.QuadPart < bytes + 64ULL * block)
        fail(L"Free the test size plus 64 MiB before running the benchmark.", ERROR_DISK_FULL);

    GUID guid{};
    check_hresult(CoCreateGuid(&guid), L"Generate benchmark file name");
    wchar_t tag[39]{};
    if (!StringFromGUID2(guid, tag, static_cast<int>(std::size(tag)))) fail(L"Format benchmark file name");
    const auto filename = (fs::path(directory) / (Text(L"FW3DiskBench-") + tag + L".tmp")).native();
    const Handle file(CreateFileW(filename.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_NO_BUFFERING | FILE_FLAG_DELETE_ON_CLOSE, nullptr));
    if (!file) win_fail(L"Create temporary benchmark file");
    verify_path(file.get(), filename);
    FILE_ATTRIBUTE_TAG_INFO attributes{};
    if (!GetFileInformationByHandleEx(file.get(), FileAttributeTagInfo, &attributes, sizeof attributes))
        win_fail(L"Inspect temporary benchmark file");
    if (attributes.FileAttributes & (FILE_ATTRIBUTE_COMPRESSED | FILE_ATTRIBUTE_ENCRYPTED | FILE_ATTRIBUTE_SPARSE_FILE))
        fail(L"Choose a folder without file compression, encryption or sparse storage.", ERROR_NOT_SUPPORTED);

    FILE_STORAGE_INFO storage{};
    if (!GetFileInformationByHandleEx(file.get(), FileStorageInfo, &storage, sizeof storage))
        win_fail(L"Read disk sector alignment");
    const auto alignment = std::max({storage.LogicalBytesPerSector, storage.PhysicalBytesPerSectorForAtomicity,
                                    storage.PhysicalBytesPerSectorForPerformance});
    const auto release = [](BYTE* memory) { VirtualFree(memory, 0, MEM_RELEASE); };
    const std::unique_ptr<BYTE, decltype(release)> buffer(
        static_cast<BYTE*>(VirtualAlloc(nullptr, block, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)), release);
    if (!buffer) win_fail(L"Allocate aligned disk benchmark buffer");
    constexpr DWORD small_block = 4096;
    if (!alignment || !storage.LogicalBytesPerSector || small_block % storage.LogicalBytesPerSector ||
        reinterpret_cast<ULONG_PTR>(buffer.get()) % alignment)
        fail(L"Unsupported disk sector alignment.", ERROR_NOT_SUPPORTED);

    // Keep 4 KiB runs short even on hard drives. Sample random blocks across the full file.
    constexpr unsigned small_count = 4096;
    std::vector<unsigned> random_offsets(static_cast<size_t>(bytes / small_block));
    std::iota(random_offsets.begin(), random_offsets.end(), 0u);
    std::mt19937 random(0x46573342u);
    std::shuffle(random_offsets.begin(), random_offsets.end(), random);
    random_offsets.resize(small_count);
    DiskBenchmarkResult result{fs::path(volume), {}};
    for (unsigned profile = 0; profile < result.transfers.size(); ++profile) {
        const DWORD chunk = profile == 0 ? block : small_block;
        const unsigned count = profile == 0 ? mib : small_count;
        auto& stats = result.transfers[profile];
        stats.bytes = static_cast<ULONGLONG>(count) * chunk;
        stats.block_bytes = chunk;
        for (const bool writing : {true, false}) {
            const unsigned phase = profile * 2 + (writing ? 0 : 1);
            if (!SetFilePointerEx(file.get(), {}, nullptr, FILE_BEGIN)) win_fail(L"Rewind benchmark file");
            double seconds = 0;
            for (unsigned i = 0; i < count; ++i) {
                check_stop(stop);
                if (writing && BCryptGenRandom(nullptr, buffer.get(), chunk, BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
                    fail(L"Generate benchmark block");
                DWORD done = 0;
                const auto start = Clock::now();
                if (profile == 2) {
                    LARGE_INTEGER offset{};
                    offset.QuadPart = static_cast<LONGLONG>(random_offsets[i]) * chunk;
                    if (!SetFilePointerEx(file.get(), offset, nullptr, FILE_BEGIN)) win_fail(L"Seek random benchmark block");
                }
                const BOOL ok = writing ? WriteFile(file.get(), buffer.get(), chunk, &done, nullptr) :
                                          ReadFile(file.get(), buffer.get(), chunk, &done, nullptr);
                if (!ok) win_fail(writing ? L"Write benchmark block" : L"Read benchmark block");
                seconds += std::chrono::duration<double>(Clock::now() - start).count();
                if (done != chunk) fail(L"Incomplete benchmark operation.", writing ? ERROR_WRITE_FAULT : ERROR_HANDLE_EOF);
                if (progress) progress->store(phase * 100 + i * 100 / count, std::memory_order_relaxed);
            }
            check_stop(stop);
            if (writing) {
                const auto start = Clock::now();
                if (!FlushFileBuffers(file.get())) win_fail(L"Flush benchmark file");
                seconds += std::chrono::duration<double>(Clock::now() - start).count();
            }
            if (seconds <= 0) fail(L"The benchmark timer did not advance.");
            (writing ? stats.write_seconds : stats.read_seconds) = seconds;
        }
    }
    if (progress) progress->store(600, std::memory_order_relaxed);
    return result;
}

} // namespace sysinfo
