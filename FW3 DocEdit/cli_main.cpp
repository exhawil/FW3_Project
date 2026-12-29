#include <windows.h>
#include <shellapi.h>

extern "C" __declspec(dllimport) int run_document_command(bool reader, int argc, wchar_t** argv);

static int dispatch(int argc, wchar_t** argv) {
#ifdef FW3_TEXT_COMMANDS
    constexpr bool reader = true;
#else
    constexpr bool reader = false;
#endif
    return run_document_command(reader, argc, argv);
}

// All C++ state and I/O live in FW3DocumentCommands.dll. Keep the Release
// launchers to Win32 argument parsing and a single call into that DLL.
#ifdef FW3_COMMAND_ENTRY
extern "C" void WINAPI document_command_entry() {
    int argc{};
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) ExitProcess(1);
    const int result = dispatch(argc, argv);
    LocalFree(argv);
    ExitProcess(static_cast<UINT>(result));
}
#else
int wmain(int argc, wchar_t** argv) {
    return dispatch(argc, argv);
}
#endif
