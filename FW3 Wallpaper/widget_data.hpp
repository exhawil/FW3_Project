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
    std::array<DailyWeather, 7> week;
    bool operator==(const WeatherReading&) const = default;
};

struct WidgetData {
    SystemUsage system;
    WeatherReading weather;
    bool operator==(const WidgetData&) const = default;
};

class WidgetFeeds {
public:
    bool refresh(const WidgetLayout& layout, const std::wstring& city);
    bool needs_timer(const WidgetLayout& layout, const std::wstring& city) const;
    void pause();
    const WidgetData& data() const { return data_; }
private:
    struct SystemJob;
    struct WeatherJob;
    std::shared_ptr<SystemJob> systemJob_;
    std::shared_ptr<WeatherJob> weatherJob_;
    std::wstring city_;
    WidgetData data_;
    std::chrono::steady_clock::time_point nextSystem_{}, nextWeather_{};
};
