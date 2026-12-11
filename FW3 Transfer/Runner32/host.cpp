#include <windows.h>

#include <array>
#include <cerrno>
#include <cwchar>

int wmain(int argc, wchar_t** argv) {
    if (argc != 6) return 2;
    std::array<DWORD, 5> args{};
    for (std::size_t i = 0; i < args.size(); ++i) {
        const auto text = argv[i + 1];
        wchar_t* end{};
        errno = 0;
        args[i] = std::wcstoul(text, &end, 10);
        if (*text < L'0' || *text > L'9' || *end || errno == ERANGE || !args[i]) return 2;
    }
    const auto [windowValue, threadId, gameValue, readyValue, stopValue] = args;
    const auto window = reinterpret_cast<HWND>(windowValue);
    const auto game = reinterpret_cast<HANDLE>(gameValue);
    const auto ready = reinterpret_cast<HANDLE>(readyValue);
    const auto stop = reinterpret_cast<HANDLE>(stopValue);
    DWORD windowOwner{};
    if (GetWindowThreadProcessId(window, &windowOwner) != threadId ||
        windowOwner != GetProcessId(game) || WaitForSingleObject(game, 0) != WAIT_TIMEOUT)
        return 3;

    const auto dll = LoadLibraryExW(L"FW3RunnerInput32.dll", nullptr,
                                  LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) return 4;
    const auto procedure = reinterpret_cast<HOOKPROC>(GetProcAddress(dll, "Fw3RunnerInputHook"));
    const auto hook = procedure ? SetWindowsHookExW(WH_GETMESSAGE, procedure, dll, threadId) : nullptr;
    if (hook) {
        HANDLE waits[]{game, stop};
        if (SetEvent(ready)) WaitForMultipleObjects(2, waits, FALSE, INFINITE);
        UnhookWindowsHookEx(hook);
    }
    FreeLibrary(dll);
    return hook ? 0 : 5;
}
