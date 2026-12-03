#include "viewer.hpp"
#include <shellapi.h>

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    using namespace imageview;
    int argc = 0;
    const auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    Target target{};
    try {
        if (args && argc > 1) target = parse_target(argc - 1, args + 1);
    } catch (const UsageError& error) {
        LocalFree(args);
        MessageBoxW(nullptr, error.message, L"FW3 ImageView", MB_OK | MB_ICONERROR);
        return 2;
    } catch (...) {
        if (args) LocalFree(args);
        return 1;
    }
    if (args) LocalFree(args);
    return run_viewer(instance, show, std::move(target));
}
