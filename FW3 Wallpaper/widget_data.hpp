#pragma once
#include "widget_layout.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

struct SystemUsage {
    int cpu = -1, memory = -1, gpu = -1, diskActive = -1;
    unsigned memoryUsedTenths{}, memoryTotalTenths{};
    std::int64_t diskRead = -1, diskWrite = -1;
    bool operator==(const SystemUsage&) const = default;
};

enum class WeatherStatus { unset, loading, ready, unavailable, stale, cityNotFound };
struct DailyWeather {
    unsigned weekday{};
    int code = -1;
    std::optional<int> meanTenths, precipitation;
    bool operator==(const DailyWeather&) const = default;
};

struct WeatherReading {
    WeatherStatus status = WeatherStatus::unset;
    std::wstring location;
    int temperature{}, humidity{}, code{}, utcOffset{};
    bool daylight{};
    static int minute_of_day(std::wstring_view stamp) {
        if (stamp.size() != 16 || stamp[13] != L':') return -1;
        for (const auto index : {11, 12, 14, 15})
            if (stamp[index] < L'0' || stamp[index] > L'9') return -1;
        const int hour = (stamp[11] - L'0') * 10 + stamp[12] - L'0';
        const int minute = (stamp[14] - L'0') * 10 + stamp[15] - L'0';
        return hour >= 0 && hour < 24 && minute >= 0 && minute < 60 ? hour * 60 + minute : -1;
    }
    int sun_marker(std::int64_t utcMinute) const {
        const int rise = minute_of_day(sunrise), set = minute_of_day(sunset);
        const int local = static_cast<int>((utcMinute + utcOffset / 60 + 1440) % 1440);
        return status == WeatherStatus::ready && rise >= 0 && set > rise && local >= rise && local <= set ? local : -1;
    }
    int next_sun_minutes(std::int64_t utcMinute) const {
        if (sun_marker(utcMinute) >= 0) return 1;
        const int rise = minute_of_day(sunrise);
        if (status != WeatherStatus::ready || rise < 0 || minute_of_day(sunset) <= rise) return 0;
        const int local = static_cast<int>((utcMinute + utcOffset / 60 + 1440) % 1440);
        return (1440 + rise - local) % 1440;
    }
    std::wstring sunrise, sunset, forecastDate;
    int windSpeed = -1, windDirection = -1, gust = -1, rainHour = -1;
    std::array<int, 12> rain{-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1};
    std::array<int, 7> uv{-1,-1,-1,-1,-1,-1,-1};
    std::array<DailyWeather, 7> week;
    bool operator==(const WeatherReading&) const = default;
};

struct WidgetData {
    std::uint64_t freeSpace{}, totalSpace{};
    wchar_t drive{};
    bool storageChecked{};
    int battery = -1, ac = -1, batteryMinutes = -1;
    bool noBattery{}, charging{}, saver{};
    SystemUsage system;
    WeatherReading weather;
    bool operator==(const WidgetData&) const = default;
};

class WidgetFeeds {
public:
    unsigned refresh(const WidgetLayout& layout, const std::wstring& city);
    unsigned next_update_ms(const WidgetLayout& layout) const;
    void pause();
    const WidgetData& data() const { return data_; }
private:
    struct SystemJob;
    struct WeatherJob;
    struct StorageJob;
    std::shared_ptr<StorageJob> storageJob_;
    std::chrono::steady_clock::time_point nextStorage_{}, nextPower_{};
    std::shared_ptr<SystemJob> systemJob_;
    std::shared_ptr<WeatherJob> weatherJob_;
    std::wstring city_;
    WidgetData data_;
    std::chrono::steady_clock::time_point nextSystem_{}, nextWeather_{};
};
