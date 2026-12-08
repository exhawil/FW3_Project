#include "viewer.hpp"
#include <shellapi.h>

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    using namespace imageview;
    int argc = 0;
    const auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    Target target{};
    ImmichStartup remote;
    try {
        if (args && argc > 1) {
            if (std::wstring_view(args[1]) == L"--immich-login") {
                if (argc != 3 || !*args[2]) throw UsageError{L"Immich 로그인 서버의 HTTPS 주소가 필요합니다."};
                remote.loginUrl = args[2];
            } else target = parse_target(argc - 1, args + 1);
        }
    } catch (const UsageError& error) {
        LocalFree(args);
        MessageBoxW(nullptr, error.message, L"FW3 ImageView", MB_OK | MB_ICONERROR);
        return 2;
    } catch (...) {
        if (args) LocalFree(args);
        return 1;
    }
    if (args) LocalFree(args);
    return run_viewer(instance, show, std::move(target), std::move(remote));
}
