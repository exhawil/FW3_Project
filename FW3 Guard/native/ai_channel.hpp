#pragma once
#include <windows.h>
#include <array>
#include <algorithm>
#include <cstdint>
#include <string>

namespace fw3::guard::detection {
using Key = std::array<unsigned char, 32>;
enum class Status : unsigned { starting, ready, failed, stopped };
enum class Choice : unsigned { reset, ad, normal };
struct Sample {
    Key key;
    std::array<float, 32> features;
    char site[254], host[254], file[81];
    unsigned width, height;
    bool html;
};
struct Result {
    Sample sample;
    unsigned score;
};
struct Channel {
    DWORD parent, worker;
    Status status;
    unsigned count, next, used;
    uint64_t revision, scans, hits;
    Sample pending[64];
    Result results[128];
    bool cpu;
};
struct Lock {
    HANDLE mutex;
    explicit Lock(HANDLE m, DWORD wait = 0) : mutex(m) {
        const auto status = WaitForSingleObject(m, wait);
        if (status != WAIT_OBJECT_0 && status != WAIT_ABANDONED) mutex = nullptr;
    }
    ~Lock() {
        if (mutex) ReleaseMutex(mutex);
    }
    explicit operator bool() const { return mutex != nullptr; }
};
struct Link {
    HANDLE mapping{}, mutex{}, wake{};
    Channel* data{};
    Link(const Link&) = delete;
    Link& operator=(const Link&) = delete;
    static std::wstring prefix() {
        TOKEN_STATISTICS stats{};
        DWORD length{};
        if (!GetTokenInformation(GetCurrentProcessToken(), TokenStatistics, &stats, sizeof(stats), &length)) return {};
        return L"Local\\FW3.Guard.AI.2." + std::to_wstring(stats.AuthenticationId.HighPart) + L"." +
               std::to_wstring(stats.AuthenticationId.LowPart);
    }
    explicit Link(bool create = false) {
        const auto name = prefix();
        if (name.empty()) return;
        mapping =
            create ? CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Channel), name.c_str())
                   : OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name.c_str());
        if (!mapping) return;
        mutex = CreateMutexW(nullptr, FALSE, (name + L".mutex").c_str());
        wake = CreateEventW(nullptr, FALSE, FALSE, (name + L".wake").c_str());
        if (mutex && wake)
            data = static_cast<Channel*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Channel)));
    }
    ~Link() {
        if (data) UnmapViewOfFile(data);
        if (wake) CloseHandle(wake);
        if (mutex) CloseHandle(mutex);
        if (mapping) CloseHandle(mapping);
    }
};
inline bool alive(DWORD pid) {
    auto p = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr;
    if (!p) return false;
    const bool ok = WaitForSingleObject(p, 0) == WAIT_TIMEOUT;
    CloseHandle(p);
    return ok;
}
} // namespace fw3::guard::detection
