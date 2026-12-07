#include "desktop.hpp"
#include "clock_options.hpp"
#include "widget_layout.hpp"

#include <cstdio>
#include <cwchar>
#include <string>
#include <string_view>

namespace {
bool query(HWND window, Command command, DWORD_PTR& result, unsigned argument = 0) {
    return window && SendMessageTimeoutW(window, controlMessage, static_cast<WPARAM>(command), argument,
        SMTO_ABORTIFHUNG | SMTO_BLOCK, 3000, &result);
}

HWND controller() { return FindWindowW(controlClass, nullptr); }

bool launch(bool background, PROCESS_INFORMATION& process) {
    wchar_t exe[32768]{};
    const DWORD length = GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
    if (!length || length >= ARRAYSIZE(exe)) return false;
    std::wstring path(exe, length);
    const auto slash = path.find_last_of(L'\\');
    if (slash == path.npos) return false;
    path.resize(slash + 1);
    path += L"FW3Wallpaper.exe";
    std::wstring args = L"\"" + path + L"\"" + (background ? L" --controller" : L"");
    STARTUPINFOW info{sizeof(info)};
    return CreateProcessW(path.c_str(), args.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &info, &process) != FALSE;
}

int status(HWND window) {
    if (!window) {
        puts("{\"running\":false,\"active\":false}");
        return 0;
    }
    DWORD_PTR active{}, presents{}, submitted{}, animations{}, animating{}, surface{}, error{}, presentResult{}, minute{}, monitor{};
    DWORD_PTR options{};
    if (!query(window, Command::active, active) || !query(window, Command::presents, presents) ||
        !query(window, Command::displayed, submitted) || !query(window, Command::transitions, animations) ||
        !query(window, Command::animating, animating) || !query(window, Command::surface, surface) ||
        !query(window, Command::lastError, error) || !query(window, Command::lastPresent, presentResult) ||
        !query(window, Command::minuteKey, minute) || !query(window, Command::monitor, monitor) ||
        !query(window, Command::clockOptions, options)) {
        fputs("Wallpaper did not respond.\n", stderr);
        return 1;
    }
    printf("{\"running\":true,\"active\":%s,\"presents\":%llu,\"accepted_presents\":%llu,"
           "\"minute_transitions\":%llu,\"animating\":%s,\"wallpaper_hwnd\":%llu,"
           "\"last_error\":%lu,\"last_present\":%lu,\"hour\":%llu,\"minute\":%llu,\"monitor\":%llu,"
           "\"clock\":{\"year\":%s,\"month_day\":%s,\"weekday\":%s,\"24_hour\":%s,\"flip_ms\":%u,\"fps\":%u}}\n",
        active ? "true" : "false", static_cast<unsigned long long>(presents), static_cast<unsigned long long>(submitted),
        static_cast<unsigned long long>(animations), animating ? "true" : "false",
        static_cast<unsigned long long>(surface), static_cast<unsigned long>(error), static_cast<unsigned long>(presentResult),
        static_cast<unsigned long long>(minute / 60), static_cast<unsigned long long>(minute % 60),
        static_cast<unsigned long long>(monitor), options & showYear ? "true" : "false",
        options & showMonthDay ? "true" : "false", options & showWeekday ? "true" : "false",
        options & use12Hour ? "false" : "true", static_cast<unsigned>(options >> 16),
        frame_rate_from_code(static_cast<unsigned>((options >> frameRateShift) & 0xfu)));
    return 0;
}

bool parse_options(int argc, wchar_t** argv, unsigned& result) {
    if (argc < 4 || argc % 2 != 0) return false;
    for (int i = 2; i < argc; i += 2) {
        const std::wstring_view name = argv[i], value = argv[i + 1];
        if (name == L"--flip-ms" || name == L"--fps") {
            wchar_t* end = nullptr;
            const auto number = wcstoul(argv[i + 1], &end, 10);
            if (value.empty() || value.front() < L'0' || value.front() > L'9' || *end) return false;
            if (name == L"--fps") {
                const auto code = frame_rate_code(number);
                if (!code) return false;
                result = (result & ~(0xfu << frameRateShift)) | (code << frameRateShift);
            } else {
                if (number < minimumFlipMs || number > maximumFlipMs) return false;
                result = (result & 0xffffu) | (number << 16);
            }
            continue;
        }
        unsigned flag = 0;
        if (name == L"--year") flag = showYear;
        else if (name == L"--month-day") flag = showMonthDay;
        else if (name == L"--weekday") flag = showWeekday;
        else if (name == L"--24-hour") flag = use12Hour;
        if (!flag || (value != L"on" && value != L"off")) return false;
        const bool enabled = value == L"on";
        result = (result & ~flag) | (flag << 8) | ((flag == use12Hour ? !enabled : enabled) ? flag : 0);
    }
    return true;
}
}

int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && std::wstring_view(argv[1]) == L"--help") {
        puts("Usage: fw3wall <start [monitor]|fullscreen [monitor]|exit-fullscreen|stop|status|layout|weather-city|options|show|quit|--help>\n"
             "  start   Apply the saved layout to the saved monitor or the given monitor number.\n"
             "  fullscreen  Open the saved layout on the saved monitor or the given monitor number.\n"
             "  exit-fullscreen  Close fullscreen and restore the previous wallpaper state (also Esc).\n"
             "  status  Print desktop state and DXGI Present counters as JSON.\n"
             "  layout  Print the saved layout. Use layout single or layout grid [topLeft topRight bottomLeft bottomRight].\n"
             "          Slots: empty, clock, calendar, weather, system.\n"
             "  weather-city [city]  Set the weather city. Omit city to clear it.\n"
             "  options --year on|off --month-day on|off --weekday on|off --24-hour on|off\n"
             "          --flip-ms 100..2000 --fps 15|24|30|60\n"
             "  show    Open the settings window.");
        return 0;
    }
    if (argc < 2) { fputs("Use fw3wall --help.\n", stderr); return 2; }
    const std::wstring_view arg = argv[1];
    unsigned argument = 0;
    WidgetLayout layout;
    bool getLayout = false, keepSlots = false;
    std::wstring weatherCity;
    if (arg == L"options") {
        if (!parse_options(argc, argv, argument)) { fputs("Use fw3wall --help for clock options.\n", stderr); return 2; }
    } else if (arg == L"layout") {
        getLayout = argc == 2;
        if (!getLayout) {
            const std::wstring_view mode = argv[2];
            if ((mode != L"single" && mode != L"grid") || (argc != 3 && (argc != 7 || mode != L"grid"))) {
                fputs("Use fw3wall layout single or layout grid [topLeft topRight bottomLeft bottomRight].\n", stderr);
                return 2;
            }
            layout.grid = mode == L"grid";
            keepSlots = argc == 3;
            if (!keepSlots) {
                for (unsigned i = 0; i < layout.slots.size(); ++i) {
                    unsigned widget = 0;
                    while (widget < widgetNames.size() && std::wstring_view(argv[i + 3]) != widgetNames[widget]) ++widget;
                    if (widget == widgetNames.size()) { fputs("Unknown widget. Use fw3wall --help.\n", stderr); return 2; }
                    layout.slots[i] = static_cast<Widget>(widget);
                }
            }
        }
    } else if (arg == L"weather-city") {
        if (argc == 3) weatherCity = argv[2];
        if (argc > 3 || !valid_weather_city(weatherCity)) {
            fputs("Use fw3wall weather-city [city], quoting multi-word city names.\n", stderr);
            return 2;
        }
    } else if (argc == 3) {
        wchar_t* end = nullptr;
        const auto parsed = wcstoul(argv[2], &end, 10);
        if ((arg != L"start" && arg != L"fullscreen") || argv[2][0] < L'0' || argv[2][0] > L'9' ||
            *end || !parsed || parsed > 65535) {
            fputs("Use fw3wall start [monitor] or fullscreen [monitor] with a positive monitor number.\n", stderr);
            return 2;
        }
        argument = parsed;
    } else if (argc != 2) {
        fputs("Use fw3wall --help.\n", stderr);
        return 2;
    }
    HWND window = controller();
    if (arg == L"status") return status(window);
    Command cmd{};
    if (arg == L"start") cmd = Command::start;
    else if (arg == L"fullscreen") cmd = Command::fullscreen;
    else if (arg == L"exit-fullscreen") cmd = Command::exitFullscreen;
    else if (arg == L"stop") cmd = Command::stop;
    else if (arg == L"show") cmd = Command::show;
    else if (arg == L"quit") cmd = Command::quit;
    else if (arg == L"options") cmd = Command::setClockOptions;
    else if (arg == L"layout") cmd = getLayout ? Command::widgetLayout : Command::setWidgetLayout;
    else if (arg == L"weather-city") cmd = Command::exitIfIdle; // The city itself is sent with WM_COPYDATA.
    else { fputs("Unknown command. Use fw3wall --help.\n", stderr); return 2; }

    DWORD spawned = 0;
    if (!window) {
        if (cmd == Command::stop || cmd == Command::quit || cmd == Command::exitFullscreen) return 0;
        PROCESS_INFORMATION process{};
        if (!launch(cmd != Command::show, process)) {
            fprintf(stderr, "Cannot launch FW3Wallpaper.exe (Win32 %lu).\n", GetLastError());
            return 1;
        }
        spawned = process.dwProcessId;
        CloseHandle(process.hThread);
        if (cmd == Command::show) { CloseHandle(process.hProcess); return 0; }
        for (int attempt = 0; attempt < 100 && !(window = controller()); ++attempt)
            if (WaitForSingleObject(process.hProcess, 30) != WAIT_TIMEOUT) break;
        CloseHandle(process.hProcess);
    }
    if (window && cmd == Command::fullscreen) {
        DWORD owner{};
        GetWindowThreadProcessId(window, &owner);
        if (owner) AllowSetForegroundWindow(owner);
    }
    DWORD_PTR result{};
    bool responded{};
    if (arg == L"layout") {
        if (getLayout || keepSlots) {
            WidgetLayout current;
            if (!query(window, Command::widgetLayout, result) || !WidgetLayout::unpack(static_cast<unsigned>(result), current)) {
                fputs("Cannot read the widget layout from the running Wallpaper version.\n", stderr);
                return 1;
            }
            if (getLayout) layout = current;
            else layout.slots = current.slots;
        }
        responded = getLayout || query(window, cmd, result, layout.packed());
    } else if (arg == L"weather-city") {
        COPYDATASTRUCT data{weatherCityCopyData, static_cast<DWORD>((weatherCity.size() + 1) * sizeof(wchar_t)), weatherCity.data()};
        responded = window && SendMessageTimeoutW(window, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data),
            SMTO_ABORTIFHUNG | SMTO_BLOCK, 3000, &result);
        result = result ? S_OK : E_FAIL;
    } else {
        responded = query(window, cmd, result, argument);
    }
    if (spawned && (arg == L"options" || arg == L"layout" || arg == L"weather-city")) {
        DWORD owner{};
        GetWindowThreadProcessId(window, &owner);
        DWORD_PTR ignored{};
        if (owner == spawned) query(window, Command::exitIfIdle, ignored);
    }
    if (!responded) { fputs("Wallpaper did not respond.\n", stderr); return 1; }
    if (FAILED(static_cast<HRESULT>(result))) {
        fprintf(stderr, "Command failed (0x%08lx).\n", static_cast<unsigned long>(result));
        return 1;
    }
    if (getLayout) {
        printf("{\"mode\":\"%s\",\"slots\":[\"%ls\",\"%ls\",\"%ls\",\"%ls\"]}\n",
            layout.grid ? "grid" : "single", widgetNames[static_cast<unsigned>(layout.slots[0])],
            widgetNames[static_cast<unsigned>(layout.slots[1])], widgetNames[static_cast<unsigned>(layout.slots[2])],
            widgetNames[static_cast<unsigned>(layout.slots[3])]);
    }
    return 0;
}
