#include <windows.h>
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cwchar>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>
#include "../FW3 UI_Core/Fw3Cli.hpp"

namespace {
constexpr auto help =
    "fw3-control apps\n"
    "fw3-control run APP COMMAND [ARG ...]\n"
    "  Use run APP --help for the target CLI. Streams and exit codes pass through.\n"
    "fw3-control sessions [--app APP]\n"
    "fw3-control attach --app APP [--hwnd HWND] COMMAND [ARG ...]\n"
    "fw3-control attach PID [--hwnd HWND] info|windows|status|capabilities|activate|subscribe\n"
    "fw3-control attach PID [--hwnd HWND] canvas info|canvas snapshot NEW.png|brush STROKE|undo|redo\n"
    "  ImageEdit example: fw3-control attach 1234 brush \"stroke:20,100,100,smooth:167B72:10,10;80,30\"\n"
    "fw3-control list-keys (--pid PID --control-id ID | --hwnd HWND)\n"
    "    --keys down[,up,page-down,page-up,home,end] --count N --interval-ms MS\n"
    "    [--mode post|input]\n"
    "\nWrites timing CSV. Input mode requires the target to remain focused.\n";

using Clock = std::chrono::steady_clock;
using Milliseconds = std::chrono::milliseconds;

struct Options {
    DWORD pid{};
    int controlId{-1};
    HWND handle{};
    std::vector<UINT> keys;
    int count{};
    int interval{};
    bool systemInput{};
};

unsigned long long number(const wchar_t* text,int base,unsigned long long maximum) {
    if (!text || *text < L'0' || *text > L'9') throw std::invalid_argument("Expected an unsigned number");
    wchar_t* end{};
    errno = 0;
    const auto result = std::wcstoull(text,&end,base);
    if (*end || errno == ERANGE || result > maximum) throw std::invalid_argument("Numeric argument is out of range");
    return result;
}

std::vector<UINT> keys(std::wstring_view value) {
    constexpr std::array names{L"up",L"down",L"page-up",L"page-down",L"home",L"end"};
    constexpr std::array codes{VK_UP,VK_DOWN,VK_PRIOR,VK_NEXT,VK_HOME,VK_END};
    std::vector<UINT> result;
    while (true) {
        const auto comma = value.find(L',');
        const auto match = std::ranges::find(names,value.substr(0,comma));
        if (match == names.end()) throw std::invalid_argument("Unknown navigation key");
        result.push_back(codes[match-names.begin()]);
        if (comma == value.npos) return result;
        value.remove_prefix(comma+1);
    }
}

Options parse(int argc,wchar_t** argv) {
    Options options;
    for (int index=2; index<argc; index+=2) {
        if (index+1 >= argc) throw std::invalid_argument("Missing option value");
        const std::wstring_view option(argv[index]);
        const auto value = argv[index+1];
        if (option == L"--pid") options.pid = static_cast<DWORD>(number(value,10,MAXDWORD));
        else if (option == L"--control-id") options.controlId = static_cast<int>(number(value,10,65535));
        else if (option == L"--hwnd") options.handle = reinterpret_cast<HWND>(
            static_cast<UINT_PTR>(number(value,0,std::numeric_limits<UINT_PTR>::max())));
        else if (option == L"--keys") options.keys = keys(value);
        else if (option == L"--count") options.count = static_cast<int>(number(value,10,4096));
        else if (option == L"--interval-ms") options.interval = static_cast<int>(number(value,10,60000));
        else if (option == L"--mode" && std::wstring_view(value) == L"input") options.systemInput = true;
        else if (option == L"--mode" && std::wstring_view(value) == L"post") options.systemInput = false;
        else throw std::invalid_argument("Unknown option");
    }
    const bool hasSelector = options.handle ? (!options.pid && options.controlId < 0) :
        (options.pid && options.controlId >= 0);
    if (!hasSelector || options.keys.empty() || !options.count || !options.interval)
        throw std::invalid_argument("Specify one target, keys, a positive count and a positive interval");
    return options;
}

struct Match {
    DWORD pid{};
    int controlId{};
    HWND control{};
    bool ambiguous{};
};

BOOL CALLBACK match_child(HWND window,LPARAM context) {
    auto& match = *reinterpret_cast<Match*>(context);
    DWORD pid{};
    GetWindowThreadProcessId(window,&pid);
    if (pid != match.pid || !IsWindowVisible(window) || GetDlgCtrlID(window) != match.controlId) return TRUE;
    if (match.control && match.control != window) match.ambiguous = true;
    match.control = window;
    return !match.ambiguous;
}

BOOL CALLBACK match_window(HWND window,LPARAM context) {
    auto& match = *reinterpret_cast<Match*>(context);
    DWORD pid{};
    GetWindowThreadProcessId(window,&pid);
    if (pid == match.pid && IsWindowVisible(window)) EnumChildWindows(window,match_child,context);
    return !match.ambiguous;
}

HWND target(const Options& options) {
    if (options.handle) {
        if (IsWindow(options.handle) && IsWindowVisible(options.handle)) return options.handle;
        throw std::runtime_error("Window handle is invalid or hidden");
    }
    Match match{options.pid,options.controlId};
    EnumWindows(match_window,reinterpret_cast<LPARAM>(&match));
    if (match.ambiguous) throw std::runtime_error("More than one visible control matches");
    if (match.control) return match.control;
    throw std::runtime_error("No visible control matches");
}

void wait_until(HANDLE timer,Clock::time_point deadline) {
    const auto remaining = deadline - Clock::now();
    if (remaining <= Clock::duration::zero()) return;
    using TimerUnit = std::chrono::duration<long long,std::ratio<1,10'000'000>>;
    LARGE_INTEGER due{};
    due.QuadPart = -std::chrono::ceil<TimerUnit>(remaining).count();
    if (timer && SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE) &&
        WaitForSingleObject(timer,INFINITE) == WAIT_OBJECT_0) return;
    std::this_thread::sleep_until(deadline);
}

void send_input(HWND window,UINT key) {
    GUITHREADINFO gui{sizeof(GUITHREADINFO)};
    if (!GetGUIThreadInfo(0,&gui) || gui.hwndFocus != window || GetAsyncKeyState(VK_CONTROL) < 0 ||
        GetAsyncKeyState(VK_SHIFT) < 0 || GetAsyncKeyState(VK_MENU) < 0)
        throw std::runtime_error("Input mode requires foreground focus on the target and no modifiers");
    INPUT events[2]{};
    for (auto& event : events) {
        event.type = INPUT_KEYBOARD;
        event.ki.wVk = static_cast<WORD>(key);
        event.ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
    }
    events[1].ki.dwFlags |= KEYEVENTF_KEYUP;
    if (SendInput(2,events,sizeof(INPUT)) != 2) throw std::runtime_error("Cannot send keyboard input");
}

void run(const Options& options) {
    const auto window = target(options);
    DWORD pid{};
    const auto thread = GetWindowThreadProcessId(window,&pid);
    const auto interval = Milliseconds(options.interval);
    const std::unique_ptr<void,decltype(&CloseHandle)> timer(
        CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_MODIFY_STATE | SYNCHRONIZE),
        CloseHandle);
    const auto start = Clock::now();
    auto deadline = start;
    std::puts("index,key,scheduled_us,posted_us");
    for (int i=0; i<options.count; ++i) {
        wait_until(timer.get(),deadline);
        DWORD current{};
        if (GetWindowThreadProcessId(window,&current) != thread || current != pid || !IsWindowVisible(window))
            throw std::runtime_error("Target window disappeared");
        const auto key = options.keys[static_cast<size_t>(i)%options.keys.size()];
        const auto scan = MapVirtualKeyW(key,MAPVK_VK_TO_VSC_EX);
        const auto flags = 1u | ((scan & 0xff) << 16) | (scan >> 8 == 0xe0 ? 0x01000000u : 0u);
        const auto posted = Clock::now();
        if (options.systemInput) send_input(window,key);
        else if (!PostMessageW(window,WM_KEYDOWN,key,flags) ||
            !PostMessageW(window,WM_KEYUP,key,flags | 0xc0000000u))
            throw std::runtime_error("Cannot post keyboard messages to target");
        const auto micros = [&](Clock::time_point tick) {
            return std::chrono::duration_cast<std::chrono::microseconds>(tick-start).count();
        };
        std::printf("%d,%u,%lld,%lld\n",i+1,key,micros(deadline),micros(posted));
        // Avoid a burst of catch-up messages if the sender is delayed.
        deadline = posted + interval;
    }
}
}

#include "ipc.hpp"

namespace {
int list_apps() {
    std::string result = "[";
    for (const auto& app : fw3::cli::catalog) {
        const auto path = fw3::cli::installed_path(app);
        if (result.size() > 1) result += ',';
        result += "{\"id\":" + fw3::ipc::quote(app.id) + ",\"executable\":" + fw3::ipc::quote(app.file) +
                  ",\"windowExecutable\":" + fw3::ipc::quote(app.windowFile) + ",\"path\":" + (path.empty() ? "null" : fw3::ipc::quote(path.native())) + "}";
    }
    result += "]\n";
    return std::fwrite(result.data(),1,result.size(),stdout) == result.size() && !std::fflush(stdout) ? 0 : 1;
}

int run_app(int argc, wchar_t** argv) {
    if (argc < 4 || !*argv[3]) throw std::invalid_argument("Expected run APP COMMAND [ARG ...]");
    if (const auto app = fw3::cli::lookup(argv[2])) {
        const auto path = fw3::cli::installed_path(*app);
        if (path.empty()) throw std::runtime_error("CLI unavailable. See fw3-control apps.");
        std::vector<std::wstring> args(argv+3,argv+argc);
        DWORD status{};
        if (!fw3::app::forward_cli(path,args,status)) {
            const auto error = GetLastError();
            const auto name = fw3::ipc::utf8(app->file);
            if (error == ERROR_ELEVATION_REQUIRED) {
                std::fprintf(stderr,"%s requires administrator privileges. Run from an elevated terminal.\n",name.c_str());
                return ERROR_ACCESS_DENIED;
            }
            throw std::runtime_error("Cannot run " + name + " (Windows error " + std::to_string(error) + ")");
        }
        return static_cast<int>(status);
    }
    throw std::invalid_argument("Unknown app. See fw3-control apps.");
}
}

int wmain(int argc,wchar_t** argv) {
    if (argc == 2 && std::wstring_view(argv[1]) == L"--help") {
        std::fputs(help,stdout);
        return 0;
    }
    try {
        if (argc == 2 && std::wstring_view(argv[1]) == L"apps") return list_apps();
        if (argc >= 2 && std::wstring_view(argv[1]) == L"run") return run_app(argc,argv);
        if(argc>=2&&(std::wstring_view(argv[1])==L"sessions"||std::wstring_view(argv[1])==L"attach"))
            return control::execute(argc,argv);
        if (argc < 2 || std::wstring_view(argv[1]) != L"list-keys") throw std::invalid_argument("See fw3-control --help");
        run(parse(argc,argv));
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr,"%s\n",error.what());
        return 1;
    }
}
