#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include "widget_data.hpp"
#include <windows.h>
#include <winhttp.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <roapi.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cwchar>
#include <format>
#include <map>
#include <vector>

namespace {
using namespace std::chrono_literals;
using namespace winrt::Windows::Data::Json;

struct CloseInternetHandle {
    void operator()(HINTERNET handle) const { WinHttpCloseHandle(handle); }
};
using InternetHandle = std::unique_ptr<void, CloseInternetHandle>;

std::string fetch_json(HINTERNET session, const wchar_t* host, const std::wstring& path) {
    if (!session) return {};
    const InternetHandle server(WinHttpConnect(session, host, INTERNET_DEFAULT_HTTPS_PORT, 0));
    if (!server) return {};
    const InternetHandle request(WinHttpOpenRequest(server.get(), L"GET", path.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!request || !WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0,
            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(request.get(), nullptr)) return {};
    DWORD status{}, size = sizeof(status);
    if (!WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) || status != 200) return {};
    std::string result;
    char buffer[4096];
    for (DWORD read{}; WinHttpReadData(request.get(), buffer, sizeof(buffer), &read);) {
        if (!read) return result;
        if (result.size() + read > 65536) return {};
        result.append(buffer, read);
    }
    return {};
}

std::wstring encode_query(const std::wstring& value) {
    constexpr wchar_t hex[] = L"0123456789ABCDEF";
    std::wstring encoded;
    for (const unsigned char c : winrt::to_string(winrt::hstring(value))) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
            encoded += static_cast<wchar_t>(c);
        } else {
            encoded += L'%';
            encoded += hex[c >> 4];
            encoded += hex[c & 15];
        }
    }
    return encoded;
}

void read_week(const JsonObject& forecast, std::array<DailyWeather, 7>& week) {
    const auto daily = forecast.GetNamedObject(L"daily", JsonObject());
    const auto dates = daily.GetNamedArray(L"time", JsonArray());
    const auto codes = daily.GetNamedArray(L"weather_code", JsonArray());
    const auto means = daily.GetNamedArray(L"temperature_2m_mean", JsonArray());
    const auto precipitation = daily.GetNamedArray(L"precipitation_probability_max", JsonArray());
    const auto count = std::min({static_cast<unsigned>(week.size()), dates.Size(), codes.Size()});
    for (unsigned i = 0; i < count; ++i) {
        const auto time = dates.GetStringAt(i);
        int year{};
        unsigned month{}, day{};
        if (time.size() != 10 || swscanf_s(time.c_str(), L"%4d-%2u-%2u", &year, &month, &day) != 3) continue;
        const auto date = std::chrono::year(year) / std::chrono::month(month) / std::chrono::day(day);
        if (!date.ok()) continue;
        auto& entry = week[i];
        entry.weekday = std::chrono::weekday(std::chrono::sys_days(date)).c_encoding();
        const auto code = codes.GetAt(i);
        if (code.ValueType() != JsonValueType::Number) continue;
        entry.code = static_cast<int>(code.GetNumber());
        if (i < means.Size()) {
            const auto mean = means.GetAt(i);
            if (mean.ValueType() == JsonValueType::Number)
                entry.meanTenths = static_cast<int>(std::lround(mean.GetNumber() * 10));
        }
        if (i < precipitation.Size()) {
            const auto chance = precipitation.GetAt(i);
            if (chance.ValueType() == JsonValueType::Number && chance.GetNumber() >= 0 && chance.GetNumber() <= 100)
                entry.precipitation = static_cast<int>(std::lround(chance.GetNumber()));
        }
    }
}

WeatherReading read_weather(const std::wstring& city) {
    WeatherReading reading;
    reading.status = WeatherStatus::unavailable;
    const InternetHandle session(WinHttpOpen(L"FW3 Wallpaper", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session || !WinHttpSetTimeouts(session.get(), 5000, 5000, 5000, 5000)) return reading;
    JsonObject locationResponse{nullptr};
    if (!JsonObject::TryParse(winrt::to_hstring(fetch_json(session.get(), L"geocoding-api.open-meteo.com",
            L"/v1/search?count=1&language=ko&name=" + encode_query(city))), locationResponse)) return reading;
    const auto results = locationResponse.GetNamedArray(L"results", JsonArray());
    if (!results.Size()) {
        reading.status = WeatherStatus::cityNotFound;
        return reading;
    }
    const auto location = results.GetObjectAt(0);
    const auto query = std::format(L"/v1/forecast?latitude={:.5f}&longitude={:.5f}"
        L"&current=temperature_2m,relative_humidity_2m,weather_code,is_day"
        L"&daily=weather_code,temperature_2m_mean,precipitation_probability_max&forecast_days=7&timezone=auto",
        location.GetNamedNumber(L"latitude"), location.GetNamedNumber(L"longitude"));
    JsonObject forecast{nullptr};
    if (!JsonObject::TryParse(winrt::to_hstring(fetch_json(session.get(), L"api.open-meteo.com", query)), forecast))
        return reading;
    const auto current = forecast.GetNamedObject(L"current");
    reading.location = location.GetNamedString(L"name");
    const auto country = location.GetNamedString(L"country", L"");
    if (!country.empty()) reading.location += L", " + std::wstring(country);
    reading.temperature = static_cast<int>(std::lround(current.GetNamedNumber(L"temperature_2m")));
    reading.humidity = static_cast<int>(std::lround(current.GetNamedNumber(L"relative_humidity_2m")));
    reading.code = static_cast<int>(current.GetNamedNumber(L"weather_code"));
    reading.daylight = current.GetNamedNumber(L"is_day") != 0;
    reading.utcOffset = static_cast<int>(forecast.GetNamedNumber(L"utc_offset_seconds", 0));
    read_week(forecast, reading.week);
    reading.status = WeatherStatus::ready;
    return reading;
}

ULONGLONG ticks(FILETIME time) {
    return (static_cast<ULONGLONG>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

bool valid_counter_sample(DWORD status) {
    return status == PDH_CSTATUS_VALID_DATA || status == PDH_CSTATUS_NEW_DATA;
}

std::vector<std::byte> counter_array(PDH_HCOUNTER counter, DWORD& count) {
    DWORD bytes{};
    if (!counter || PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &count, nullptr) != PDH_MORE_DATA)
        return {};
    std::vector<std::byte> buffer(bytes);
    const auto items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer.data());
    if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &count, items) != ERROR_SUCCESS)
        return {};
    return buffer;
}

template<class Job>
bool submit(const std::shared_ptr<Job>& job) {
    auto context = std::make_unique<std::shared_ptr<Job>>(job);
    job->done.store(false, std::memory_order_relaxed);
    if (!TrySubmitThreadpoolCallback([](PTP_CALLBACK_INSTANCE, void* parameter) {
            const std::unique_ptr<std::shared_ptr<Job>> owner(static_cast<std::shared_ptr<Job>*>(parameter));
            auto& work = **owner;
            work.run();
            work.done.store(true, std::memory_order_release);
        }, context.get(), nullptr)) return false;
    context.release();
    return true;
}
}

struct WidgetFeeds::SystemJob {
    std::atomic_bool done{};
    SystemUsage result;
    PDH_HQUERY query{};
    PDH_HCOUNTER gpu{}, diskRead{}, diskWrite{}, diskIdle{};
    bool openedQuery{};
    ULONGLONG totalTicks{}, idleTicks{};
    ~SystemJob() { if (query) PdhCloseQuery(query); }

    int read_gpu() const {
        DWORD count{};
        const auto buffer = counter_array(gpu, count);
        if (buffer.empty()) return -1;
        const auto* items = reinterpret_cast<const PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer.data());
        // Instances are per process. Sum each physical engine independently.
        std::map<std::wstring_view, double> engines;
        double busiest{};
        for (DWORD i = 0; i < count; ++i) {
            const auto& item = items[i];
            if (!valid_counter_sample(item.FmtValue.CStatus)) continue;
            const std::wstring_view name(item.szName);
            const auto engine = name.find(L"_luid_");
            if (engine == name.npos) continue;
            busiest = std::max(busiest, engines[name.substr(engine)] += item.FmtValue.doubleValue);
        }
        return engines.empty() ? -1 : static_cast<int>(std::lround(std::clamp(busiest, 0.0, 100.0)));
    }

    int read_disk_active() const {
        DWORD count{};
        const auto buffer = counter_array(diskIdle, count);
        if (buffer.empty()) return -1;
        const auto* items = reinterpret_cast<const PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer.data());
        double busiest = -1;
        for (DWORD i = 0; i < count; ++i) {
            const auto& item = items[i];
            if (valid_counter_sample(item.FmtValue.CStatus) && _wcsicmp(item.szName, L"_Total") != 0 &&
                std::isfinite(item.FmtValue.doubleValue)) {
                busiest = std::max(busiest, 100.0 - std::clamp(item.FmtValue.doubleValue, 0.0, 100.0));
            }
        }
        return static_cast<int>(std::lround(busiest));
    }

    static std::int64_t read_disk(PDH_HCOUNTER counter) {
        PDH_FMT_COUNTERVALUE value{};
        if (!counter || PdhGetFormattedCounterValue(counter, PDH_FMT_LARGE | PDH_FMT_NOCAP100, nullptr, &value) != ERROR_SUCCESS ||
            !valid_counter_sample(value.CStatus)) return -1;
        return std::max<std::int64_t>(0, value.largeValue);
    }

    void run() noexcept {
        result = {};
        FILETIME idle{}, kernel{}, user{};
        if (GetSystemTimes(&idle, &kernel, &user)) {
            const auto total = ticks(kernel) + ticks(user);
            const auto idleNow = ticks(idle);
            if (totalTicks && total > totalTicks && idleNow >= idleTicks) {
                const auto busy = 1.0 - static_cast<double>(idleNow - idleTicks) / static_cast<double>(total - totalTicks);
                result.cpu = static_cast<int>(std::lround(std::clamp(busy, 0.0, 1.0) * 100));
            }
            totalTicks = total;
            idleTicks = idleNow;
        }
        MEMORYSTATUSEX memory{sizeof(memory)};
        if (GlobalMemoryStatusEx(&memory)) {
            constexpr auto gib = 1024ull * 1024 * 1024;
            result.memory = static_cast<int>(memory.dwMemoryLoad);
            result.memoryUsedTenths = static_cast<unsigned>((memory.ullTotalPhys - memory.ullAvailPhys) * 10 / gib);
            result.memoryTotalTenths = static_cast<unsigned>(memory.ullTotalPhys * 10 / gib);
        }
        if (!openedQuery) {
            openedQuery = true;
            if (PdhOpenQueryW(nullptr, 0, &query) == ERROR_SUCCESS) {
                PdhAddEnglishCounterW(query, LR"(\GPU Engine(*)\Utilization Percentage)", 0, &gpu);
                PdhAddEnglishCounterW(query, LR"(\PhysicalDisk(_Total)\Disk Read Bytes/sec)", 0, &diskRead);
                PdhAddEnglishCounterW(query, LR"(\PhysicalDisk(_Total)\Disk Write Bytes/sec)", 0, &diskWrite);
                PdhAddEnglishCounterW(query, LR"(\PhysicalDisk(*)\% Idle Time)", 0, &diskIdle);
            }
        }
        if (query && PdhCollectQueryData(query) == ERROR_SUCCESS) {
            result.diskRead = read_disk(diskRead);
            result.diskWrite = read_disk(diskWrite);
            try { result.gpu = read_gpu(); } catch (...) { result.gpu = -1; }
            try { result.diskActive = read_disk_active(); } catch (...) { result.diskActive = -1; }
        }
    }
};

struct WidgetFeeds::WeatherJob {
    std::atomic_bool done{};
    std::wstring city;
    WeatherReading result;

    void run() noexcept {
        result.status = WeatherStatus::unavailable;
        const auto apartment = RoInitialize(RO_INIT_MULTITHREADED);
        if (FAILED(apartment)) return;
        try { result = read_weather(city); } catch (...) {}
        RoUninitialize();
    }
};

bool WidgetFeeds::refresh(const WidgetLayout& layout, const std::wstring& city) {
    const auto now = std::chrono::steady_clock::now();
    bool changed = false;
    if (layout.shows(Widget::system)) {
        if (!systemJob_) {
            systemJob_ = std::make_shared<SystemJob>();
            if (!submit(systemJob_)) systemJob_.reset();
            nextSystem_ = now + 2s;
        }
        if (systemJob_ && systemJob_->done.load(std::memory_order_acquire)) {
            changed |= systemJob_->result != data_.system;
            data_.system = systemJob_->result;
            if (now >= nextSystem_) {
                nextSystem_ = now + 2s;
                if (!submit(systemJob_)) systemJob_.reset();
            }
        }
    } else {
        systemJob_.reset();
        data_.system = {};
    }
    const auto requested = layout.shows(Widget::weather) ? std::wstring_view(city) : std::wstring_view{};
    if (requested != city_) {
        city_ = requested;
        nextWeather_ = {};
        data_.weather = {};
        if (!city_.empty()) data_.weather.status = WeatherStatus::loading;
        changed = true;
    }
    if (weatherJob_ && weatherJob_->done.load(std::memory_order_acquire)) {
        if (weatherJob_->city == city_) {
            auto& result = weatherJob_->result;
            const bool good = result.status == WeatherStatus::ready;
            nextWeather_ = now + (good ? 30min : 5min);
            if (good) {
                const auto local = std::chrono::system_clock::now() + std::chrono::seconds(result.utcOffset);
                const auto midnight = std::chrono::floor<std::chrono::days>(local) + std::chrono::days(1);
                nextWeather_ = std::min(nextWeather_, now + std::chrono::ceil<std::chrono::seconds>(midnight - local));
            }
            if (!good && (data_.weather.status == WeatherStatus::ready || data_.weather.status == WeatherStatus::stale))
                data_.weather.status = WeatherStatus::stale;
            else
                data_.weather = std::move(result);
            changed = true;
        }
        weatherJob_.reset();
    }
    if (!city_.empty() && !weatherJob_ && now >= nextWeather_) {
        weatherJob_ = std::make_shared<WeatherJob>();
        weatherJob_->city = city_;
        if (!submit(weatherJob_)) {
            weatherJob_.reset();
            nextWeather_ = now + 5min;
            data_.weather.status = WeatherStatus::unavailable;
            changed = true;
        }
    }
    return changed;
}

bool WidgetFeeds::needs_timer(const WidgetLayout& layout, const std::wstring& city) const {
    return layout.shows(Widget::system) || (layout.shows(Widget::weather) && !city.empty());
}

void WidgetFeeds::pause() {
    systemJob_.reset();
    data_.system = {};
}
