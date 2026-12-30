#pragma once

#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <charconv>
#include <sstream>
#include <string_view>

namespace fw3::maildate {

struct Date {
    SYSTEMTIME time{};
    int offset{};
    bool hasZone{};
};

inline int month_number(std::string_view name) {
    constexpr std::string_view months = "JanFebMarAprMayJunJulAugSepOctNovDec";
    const auto pos = months.find(name.substr(0,3));
    return name.size() >= 3 && pos != months.npos && pos % 3 == 0 ? static_cast<int>(pos / 3 + 1) : 0;
}

inline Date parse(std::string_view text, bool outlook = false) {
    if (const auto comma = text.find(','); comma != text.npos) text.remove_prefix(comma + 1);
    std::istringstream fields{std::string(text)};
    int day{}, year{}, hh{}, mm{}, ss{};
    std::string month, clock, zone;
    if (outlook) {
        char comma{};
        if (!(fields >> month >> day >> comma >> year >> clock >> zone) || comma != ',' ||
            (zone != "AM" && zone != "PM")) return {};
    } else if (!(fields >> day >> month >> year >> clock)) return {};
    const auto monthNumber = month_number(month);
    if (!monthNumber || day < 1 || day > 31 ||
        sscanf_s(clock.c_str(),"%2d:%2d:%2d",&hh,&mm,&ss) < 2) return {};
    if (outlook) {
        if (hh < 1 || hh > 12) return {};
        hh = hh % 12 + (zone == "PM" ? 12 : 0);
    }
    if (year >= 0 && year < 100) year += year >= 50 ? 1900 : 2000;
    if (year < 1601 || year > 9999 || hh < 0 || hh > 23 || mm < 0 || mm > 59 || ss < 0 || ss > 60) return {};
    Date result{{static_cast<WORD>(year),static_cast<WORD>(monthNumber),0,static_cast<WORD>(day),
        static_cast<WORD>(hh),static_cast<WORD>(mm),static_cast<WORD>(ss < 60 ? ss : 59),0}};
    FILETIME probe{};
    if (!SystemTimeToFileTime(&result.time,&probe)) return {};
    if (!outlook && fields >> zone) {
        if (zone == "UT" || zone == "UTC" || zone == "GMT") result.hasZone = true;
        else if (zone.size() == 5 && (zone[0] == '+' || zone[0] == '-') &&
                 zone.find_first_not_of("0123456789",1) == zone.npos) {
            const int hours = (zone[1] - '0') * 10 + zone[2] - '0';
            const int minutes = (zone[3] - '0') * 10 + zone[4] - '0';
            if (hours <= 23 && minutes <= 59 && zone != "-0000") {
                result.hasZone = true;
                result.offset = (hours * 60 + minutes) * (zone[0] == '-' ? -1 : 1);
            }
        }
    }
    return result;
}

inline SYSTEMTIME at_offset(const Date& date, int offset) {
    if (!date.time.wYear) return {};
    FILETIME ft{};
    if (!SystemTimeToFileTime(&date.time,&ft)) return {};
    const auto ticks = static_cast<std::int64_t>((static_cast<std::uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime)
        + (offset - date.offset) * 600000000LL;
    if (ticks < 0) return {};
    const FILETIME adjusted{static_cast<DWORD>(ticks),static_cast<DWORD>(ticks >> 32)};
    SYSTEMTIME value{};
    return FileTimeToSystemTime(&adjusted,&value) && value.wYear <= 9999 ? value : SYSTEMTIME{};
}

inline SYSTEMTIME compact_timestamp(std::string_view key) {
    if (key.size() != 8 && key.size() != 14) return {};
    const auto part = [&](size_t start,size_t len) {
        unsigned value{};
        const auto last = key.data() + start + len;
        const auto result = std::from_chars(key.data() + start,last,value);
        return static_cast<WORD>(result.ec == std::errc{} && result.ptr == last ? value : 0);
    };
    SYSTEMTIME time{part(0,4),part(4,2),0,part(6,2)};
    if (key.size() == 14) {
        time.wHour = part(8,2);
        time.wMinute = part(10,2);
        time.wSecond = part(12,2);
    }
    return time;
}

inline SYSTEMTIME local_time(const SYSTEMTIME& utc, const DYNAMIC_TIME_ZONE_INFORMATION* zone = nullptr) {
    SYSTEMTIME local{};
    return utc.wYear && SystemTimeToTzSpecificLocalTimeEx(zone,&utc,&local) ? local : SYSTEMTIME{};
}

inline std::wstring korean(std::string_view text, bool compact = false) {
    auto date = parse(text);
    if (!date.time.wYear) date = parse(text,true);
    if (!date.time.wYear) return {};
    const auto utc = at_offset(date,0);
    const auto time = date.hasZone ? local_time(utc) : date.time;
    if (!time.wYear) return {};
    wchar_t suffix[24]{};
    if (date.hasZone && !compact) {
        const auto minutes = [](const SYSTEMTIME& t) {
            FILETIME ft{};
            SystemTimeToFileTime(&t,&ft);
            return ((static_cast<std::int64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime) / 600000000LL;
        };
        const int offset = static_cast<int>(minutes(time) - minutes(utc));
        swprintf_s(suffix,L" (UTC%c%02d:%02d)",offset < 0 ? L'-' : L'+',abs(offset)/60,abs(offset)%60);
    }
    wchar_t value[64]{};
    if (compact)
        swprintf_s(value,L"%u.%02u.%02u %02u:%02u",time.wYear,time.wMonth,time.wDay,time.wHour,time.wMinute);
    else
        swprintf_s(value,L"%u년 %u월 %u일 %02u:%02u:%02u%ls",time.wYear,time.wMonth,time.wDay,time.wHour,
                   time.wMinute,time.wSecond,suffix);
    return value;
}

}
