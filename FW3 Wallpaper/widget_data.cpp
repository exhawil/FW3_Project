#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include "widget_data.hpp"
#include "preferences_file.hpp"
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
#include <tuple>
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

std::string read_cached_json(const std::filesystem::path& path) {
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {};
    LARGE_INTEGER size{};
    std::string json;
    DWORD read{};
    if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= 131072) {
        json.resize(static_cast<size_t>(size.QuadPart));
        if (!ReadFile(file, json.data(), static_cast<DWORD>(json.size()), &read, nullptr) || read != json.size()) json.clear();
    }
    CloseHandle(file);
    return json;
}

void save_cached_json(const std::filesystem::path& path, const JsonObject& entry) {
    if (path.empty()) return;
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) return;
    const auto json = winrt::to_string(entry.Stringify());
    if (json.empty() || json.size() > 131072) return;
    auto tmp = path;
    tmp += L".tmp";
    const HANDLE file = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written{};
    const bool ok = WriteFile(file, json.data(), static_cast<DWORD>(json.size()), &written, nullptr) && written == json.size();
    CloseHandle(file);
    if (!ok || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) DeleteFileW(tmp.c_str());
}

WeatherReading decode_forecast(const JsonObject& location, const JsonObject& forecast) {
    WeatherReading reading;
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
    const auto daily = forecast.GetNamedObject(L"daily");
    auto first = [&](const wchar_t* key) -> std::wstring {
        const auto values = daily.GetNamedArray(key, JsonArray());
        return values.Size() && values.GetAt(0).ValueType() == JsonValueType::String
            ? std::wstring(values.GetStringAt(0)) : std::wstring{};
    };
    reading.forecastDate = first(L"time");
    reading.sunrise = first(L"sunrise");
    reading.sunset = first(L"sunset");
    auto rounded = [](double n) { return static_cast<int>(std::lround(n)); };
    reading.windSpeed = rounded(current.GetNamedNumber(L"wind_speed_10m", -1));
    reading.windDirection = rounded(current.GetNamedNumber(L"wind_direction_10m", -1));
    reading.gust = rounded(current.GetNamedNumber(L"wind_gusts_10m", -1));
    const auto uv = daily.GetNamedArray(L"uv_index_max", JsonArray());
    for (unsigned i = 0; i < reading.uv.size() && i < uv.Size(); ++i)
        if (uv.GetAt(i).ValueType() == JsonValueType::Number) reading.uv[i] = rounded(uv.GetNumberAt(i));
    const auto hourly = forecast.GetNamedObject(L"hourly", JsonObject());
    const auto hours = hourly.GetNamedArray(L"time", JsonArray());
    const auto chances = hourly.GetNamedArray(L"precipitation_probability", JsonArray());
    const auto now = current.GetNamedString(L"time", L"");
    for (unsigned i = 0; i < hours.Size(); ++i) {
        const auto stamp = hours.GetStringAt(i);
        if (stamp.size() < 16 || now.size() < 16 || std::wstring_view(stamp).substr(0,13) != std::wstring_view(now).substr(0,13)) continue;
        reading.rainHour = (stamp[11] - L'0') * 10 + stamp[12] - L'0';
        for (unsigned j = 0; j < reading.rain.size() && i+j < chances.Size(); ++j)
            if (chances.GetAt(i+j).ValueType() == JsonValueType::Number) reading.rain[j] = rounded(chances.GetNumberAt(i+j));
        break;
    }
    reading.status = WeatherStatus::ready;
    return reading;
}

WeatherReading read_weather(const std::wstring& city, std::chrono::seconds& remaining) {
    using namespace std::chrono;
    auto path = preferences_path();
    if (!path.empty()) path.replace_filename(L"weather-cache.json");
    WeatherReading fallback;
    fallback.status = WeatherStatus::unavailable;
    JsonObject location{nullptr};
    const auto now = floor<seconds>(system_clock::now());
    if (!path.empty()) {
        try {
            JsonObject saved{nullptr};
            const auto bytes = read_cached_json(path);
            if (!bytes.empty() && JsonObject::TryParse(winrt::to_hstring(bytes), saved) &&
                saved.GetNamedString(L"city") == city) {
                auto place = saved.GetNamedObject(L"location");
                const double lat = place.GetNamedNumber(L"latitude"), lon = place.GetNamedNumber(L"longitude");
                if (!std::isfinite(lat) || std::abs(lat) > 90 || !std::isfinite(lon) || std::abs(lon) > 180)
                    throw winrt::hresult_invalid_argument();
                auto stored = decode_forecast(place, saved.GetNamedObject(L"forecast"));
                const auto stamp = saved.GetNamedNumber(L"received");
                const auto current = now.time_since_epoch().count();
                if (std::isfinite(stamp) && stamp >= 0 && stamp <= static_cast<double>(current)) {
                    location = place;
                    const sys_seconds received{seconds(static_cast<long long>(stamp))};
                    const auto offset = seconds(stored.utcOffset);
                    const auto midnight = floor<days>(received + offset) + days(1) - offset;
                    const auto expires = std::min(received + 30min, time_point_cast<seconds>(midnight));
                    if (expires > now && saved.GetNamedObject(L"forecast").HasKey(L"hourly")) {
                        remaining = expires - now;
                        return stored;
                    }
                    stored.status = WeatherStatus::stale;
                    fallback = std::move(stored);
                }
            }
        } catch (const winrt::hresult_error&) {}
    }

    const InternetHandle session(WinHttpOpen(L"FW3 Wallpaper", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session || !WinHttpSetTimeouts(session.get(), 5000, 5000, 5000, 5000)) return fallback;
    if (!location) {
        JsonObject response{nullptr};
        if (!JsonObject::TryParse(winrt::to_hstring(fetch_json(session.get(), L"geocoding-api.open-meteo.com",
                L"/v1/search?count=1&language=ko&name=" + encode_query(city))), response)) return fallback;
        const auto results = response.GetNamedArray(L"results", JsonArray());
        if (!results.Size()) {
            fallback.status = WeatherStatus::cityNotFound;
            return fallback;
        }
        location = results.GetObjectAt(0);
    }
    const auto query = std::format(L"/v1/forecast?latitude={:.5f}&longitude={:.5f}"
        L"&current=temperature_2m,relative_humidity_2m,weather_code,is_day,wind_speed_10m,wind_direction_10m,wind_gusts_10m"
        L"&hourly=precipitation_probability&forecast_hours=24"
        L"&daily=weather_code,temperature_2m_mean,precipitation_probability_max,sunrise,sunset,uv_index_max&forecast_days=7&timezone=auto",
        location.GetNamedNumber(L"latitude"), location.GetNamedNumber(L"longitude"));
    JsonObject forecast{nullptr};
    if (!JsonObject::TryParse(winrt::to_hstring(fetch_json(session.get(), L"api.open-meteo.com", query)), forecast))
        return fallback;
    auto reading = decode_forecast(location, forecast);
    const JsonObject saved;
    saved.SetNamedValue(L"city", JsonValue::CreateStringValue(city));
    saved.SetNamedValue(L"location", location);
    saved.SetNamedValue(L"forecast", forecast);
    saved.SetNamedValue(L"received", JsonValue::CreateNumberValue(static_cast<double>(floor<seconds>(system_clock::now()).time_since_epoch().count())));
    save_cached_json(path, saved);
    return reading;
}

ULONGLONG ticks(FILETIME time) {
    return (static_cast<ULONGLONG>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

bool valid_counter_sample(DWORD status) {
    return status == PDH_CSTATUS_VALID_DATA || status == PDH_CSTATUS_NEW_DATA;
}

const PDH_FMT_COUNTERVALUE_ITEM_W* counter_array(PDH_HCOUNTER counter, std::vector<std::byte>& buffer, DWORD& count) {
    if (!counter) return nullptr;
    DWORD bytes = static_cast<DWORD>(buffer.size());
    auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer.data());
    auto status = PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &count, items);
    if (status == PDH_MORE_DATA || (status == PDH_INVALID_ARGUMENT && !buffer.empty())) {
        if (!buffer.empty()) {
            bytes = 0;
            if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &count, nullptr) != PDH_MORE_DATA) return nullptr;
        }
        buffer.resize(bytes);
        items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer.data());
        status = PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &count, items);
    }
    return status == ERROR_SUCCESS ? items : nullptr;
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

    std::vector<std::byte> counterBuffer;

    int read_gpu() {
        DWORD count{};
        const auto* items = counter_array(gpu, counterBuffer, count);
        if (!items) return -1;
        // Instances are per process. Sum each physical engine independently.
        std::map<std::wstring_view, double> engines;
        bool valid = false;
        double busiest{};
        for (DWORD i = 0; i < count; ++i) {
            const auto& item = items[i];
            if (!valid_counter_sample(item.FmtValue.CStatus)) continue;
            // Once an engine is confirmed, idle process instances cannot change its total.
            if (valid && item.FmtValue.doubleValue == 0) continue;
            const std::wstring_view name(item.szName);
            const auto engine = name.find(L"_luid_");
            if (engine == name.npos) continue;
            valid = true;
            if (item.FmtValue.doubleValue == 0) continue;
            busiest = std::max(busiest, engines[name.substr(engine)] += item.FmtValue.doubleValue);
        }
        return !valid ? -1 : static_cast<int>(std::lround(std::clamp(busiest, 0.0, 100.0)));
    }

    int read_disk_active() {
        DWORD count{};
        const auto* items = counter_array(diskIdle, counterBuffer, count);
        if (!items) return -1;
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

struct WidgetFeeds::StorageJob {
    std::atomic_bool done{};
    ULARGE_INTEGER available{}, total{};
    wchar_t drive{};
    void run() noexcept {
        wchar_t dir[MAX_PATH]{};
        const auto size = GetWindowsDirectoryW(dir, MAX_PATH);
        if (size < 3 || size >= MAX_PATH || dir[1] != L':') return;
        dir[3] = 0;
        if (GetDiskFreeSpaceExW(dir, &available, &total, nullptr)) drive = dir[0];
    }
};

struct WidgetFeeds::WeatherJob {
    std::atomic_bool done{};
    std::wstring city;
    WeatherReading result;
    std::chrono::seconds remaining{30min};

    void run() noexcept {
        result.status = WeatherStatus::unavailable;
        const auto apartment = RoInitialize(RO_INIT_MULTITHREADED);
        if (FAILED(apartment)) return;
        try { result = read_weather(city, remaining); } catch (...) {}
        RoUninitialize();
    }
};

unsigned WidgetFeeds::refresh(const WidgetLayout& layout, const std::wstring& city) {
    const auto now = std::chrono::steady_clock::now();
    unsigned changed = 0;
    if (layout.shows(Widget::storage)) {
        if (storageJob_ && storageJob_->done.load(std::memory_order_acquire)) {
            if (!data_.storageChecked || data_.freeSpace != storageJob_->available.QuadPart || data_.totalSpace != storageJob_->total.QuadPart || data_.drive != storageJob_->drive)
                changed |= widget_bit(Widget::storage);
            data_.freeSpace = storageJob_->available.QuadPart;
            data_.totalSpace = storageJob_->total.QuadPart;
            data_.drive = storageJob_->drive;
            data_.storageChecked = true;
            storageJob_.reset();
        }
        if (!storageJob_ && now >= nextStorage_) {
            nextStorage_ = now + 1min;
            storageJob_ = std::make_shared<StorageJob>();
            if (!submit(storageJob_)) storageJob_.reset();
        }
    } else { storageJob_.reset(); nextStorage_ = {}; }
    if (layout.shows(Widget::power) && now >= nextPower_) {
        const auto powerState = [&] { return std::make_tuple(data_.ac, data_.battery, data_.noBattery,
            data_.charging, data_.saver, data_.batteryMinutes); };
        const auto before = powerState();
        SYSTEM_POWER_STATUS p{};
        const bool ok = GetSystemPowerStatus(&p) != FALSE;
        data_.ac = ok && p.ACLineStatus < 2 ? p.ACLineStatus : -1;
        data_.battery = ok && p.BatteryLifePercent <= 100 ? p.BatteryLifePercent : -1;
        data_.noBattery = ok && p.BatteryFlag != 255 && (p.BatteryFlag & 128);
        data_.charging = ok && p.BatteryFlag != 255 && (p.BatteryFlag & 8);
        data_.saver = ok && p.SystemStatusFlag == 1;
        data_.batteryMinutes = ok && p.BatteryLifeTime != DWORD(-1) ? static_cast<int>(p.BatteryLifeTime / 60) : -1;
        if (powerState() != before) changed |= widget_bit(Widget::power);
        nextPower_ = now + 1min;
    } else if (!layout.shows(Widget::power)) nextPower_ = {};
    constexpr unsigned weatherMask = widget_bit(Widget::weather) | widget_bit(Widget::sun) | widget_bit(Widget::rain) | widget_bit(Widget::wind) | widget_bit(Widget::uv);
    if (layout.shows(Widget::system)) {
        if (!systemJob_) {
            systemJob_ = std::make_shared<SystemJob>();
            if (!submit(systemJob_)) systemJob_.reset();
            nextSystem_ = now + 2s;
        }
        if (systemJob_ && systemJob_->done.load(std::memory_order_acquire)) {
            if (systemJob_->result != data_.system) changed |= widget_bit(Widget::system);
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
    const auto requested = layout.weather_board() ? std::wstring_view(city) : std::wstring_view{};
    if (requested != city_) {
        city_ = requested;
        nextWeather_ = {};
        data_.weather = {};
        if (!city_.empty()) data_.weather.status = WeatherStatus::loading;
        changed |= weatherMask;
    }
    if (weatherJob_ && weatherJob_->done.load(std::memory_order_acquire)) {
        if (weatherJob_->city == city_) {
            auto& result = weatherJob_->result;
            const bool good = result.status == WeatherStatus::ready;
            nextWeather_ = now + (good ? weatherJob_->remaining : 5min);
            if (good) {
                const auto local = std::chrono::system_clock::now() + std::chrono::seconds(result.utcOffset);
                const auto midnight = std::chrono::floor<std::chrono::days>(local) + std::chrono::days(1);
                nextWeather_ = std::min(nextWeather_, now + std::chrono::ceil<std::chrono::seconds>(midnight - local));
            }
            if (!good && (data_.weather.status == WeatherStatus::ready || data_.weather.status == WeatherStatus::stale))
                data_.weather.status = WeatherStatus::stale;
            else
                data_.weather = std::move(result);
            changed |= weatherMask;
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
            changed |= weatherMask;
        }
    }
    return changed;
}

unsigned WidgetFeeds::next_update_ms(const WidgetLayout& layout) const {
    using namespace std::chrono;
    const auto now = steady_clock::now();
    auto next = steady_clock::time_point::max();
    if (layout.shows(Widget::system)) {
        next = nextSystem_;
        if (next <= now && systemJob_ && !systemJob_->done.load(std::memory_order_acquire))
            next = now + seconds(1);
    }
    if (layout.shows(Widget::storage)) next = std::min(next, storageJob_ ? now + seconds(1) : nextStorage_);
    if (layout.shows(Widget::power)) next = std::min(next, nextPower_);
    if (!city_.empty()) next = std::min(next, weatherJob_ ? now + seconds(1) : nextWeather_);
    if (next == steady_clock::time_point::max()) return 0;
    return static_cast<unsigned>(std::clamp<long long>(ceil<milliseconds>(next - now).count(), 100, 1800000));
}

void WidgetFeeds::pause() {
    systemJob_.reset();
    data_.system = {};
}
