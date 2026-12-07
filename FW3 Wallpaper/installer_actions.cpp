#include "desktop.hpp"
#include <msiquery.h>
#include <shlobj.h>
#include <userenv.h>
#include <wtsapi32.h>
#include <memory>
#include <string_view>

namespace {
struct CloseWinHandle {
    void operator()(HANDLE handle) const { CloseHandle(handle); }
};
using Handle = std::unique_ptr<void, CloseWinHandle>;
HMODULE actionModule{};
constexpr unsigned closeFailed = 16, closeTimedOut = 17;

std::wstring property(MSIHANDLE install, const wchar_t* name) {
    wchar_t unused{};
    DWORD length{};
    if (MsiGetPropertyW(install, name, &unused, &length) != ERROR_MORE_DATA) return {};
    std::wstring value(static_cast<size_t>(length) + 1, L'\0');
    ++length;
    if (MsiGetPropertyW(install, name, value.data(), &length) != ERROR_SUCCESS) return {};
    value.resize(length);
    return value;
}

UINT report(MSIHANDLE install, const wchar_t* text, UINT result) {
    if (const auto record = MsiCreateRecord(0)) {
        MsiRecordSetStringW(record, 0, text);
        MsiProcessMessage(install, result == ERROR_SUCCESS ? INSTALLMESSAGE_INFO : INSTALLMESSAGE_ERROR, record);
        MsiCloseHandle(record);
    }
    return result;
}

bool request(HWND window, Command command, DWORD_PTR& reply) {
    return SendMessageTimeoutW(window, controlMessage, static_cast<WPARAM>(command), 0,
        SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT, 3000, &reply) != 0;
}

std::wstring installed_folder() {
    PWSTR programFiles{};
    if (FAILED(SHGetKnownFolderPath(FOLDERID_ProgramFilesX64, 0, nullptr, &programFiles))) return {};
    const std::wstring folder = std::wstring(programFiles) + L"\\FW3 Wallpaper\\";
    CoTaskMemFree(programFiles);
    return folder;
}

struct RestartRequest {
    unsigned state{};
    DWORD session{};
    std::wstring folder;

    bool load(const std::wstring& value) {
        const auto first = value.find(L'|');
        const auto second = first == value.npos ? value.npos : value.find(L'|', first + 1);
        if (first != 1 || second == value.npos || value.front() < L'1' || value.front() > L'3') return false;
        wchar_t* end{};
        session = wcstoul(value.c_str() + first + 1, &end, 10);
        if (end != value.c_str() + second || second == first + 1 || !session) return false;
        state = static_cast<unsigned>(value.front() - L'0');
        folder = value.substr(second + 1);
        const auto trusted = installed_folder();
        return !trusted.empty() && CompareStringOrdinal(folder.c_str(), -1, trusted.c_str(), -1, TRUE) == CSTR_EQUAL;
    }
};

Handle start_in_session(const std::wstring& path, std::wstring command, const std::wstring& folder, DWORD targetSession) {
    wchar_t desktop[] = L"winsta0\\default";
    STARTUPINFOW startup{sizeof(startup)};
    startup.lpDesktop = desktop;
    PROCESS_INFORMATION process{};
    DWORD session{};
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    if (session == targetSession) {
        HANDLE rawToken{};
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &rawToken)) return {};
        const Handle ownToken(rawToken);
        TOKEN_ELEVATION elevation{};
        DWORD size{};
        if (!GetTokenInformation(ownToken.get(), TokenElevation, &elevation, sizeof(elevation), &size)) return {};
        if (!elevation.TokenIsElevated) {
            if (!CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                    folder.c_str(), &startup, &process)) return {};
        } else {
            DWORD shellPid{};
            GetWindowThreadProcessId(GetShellWindow(), &shellPid);
            const Handle shell(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, shellPid));
            if (!shell || !OpenProcessToken(shell.get(), TOKEN_QUERY | TOKEN_DUPLICATE, &rawToken)) return {};
            const Handle shellToken(rawToken);
            if (!DuplicateTokenEx(shellToken.get(), TOKEN_QUERY | TOKEN_DUPLICATE | TOKEN_ASSIGN_PRIMARY,
                    nullptr, SecurityImpersonation, TokenPrimary, &rawToken)) return {};
            const Handle userToken(rawToken);
            if (!CreateProcessWithTokenW(userToken.get(), 0, path.c_str(), command.data(), 0, nullptr,
                    folder.c_str(), &startup, &process)) return {};
        }
    } else {
        HANDLE rawToken{};
        if (session != 0 || !WTSQueryUserToken(targetSession, &rawToken)) return {};
        const Handle token(rawToken);
        void* environment{};
        if (!CreateEnvironmentBlock(&environment, token.get(), FALSE)) return {};
        const BOOL started = CreateProcessAsUserW(token.get(), path.c_str(), command.data(), nullptr, nullptr,
            FALSE, CREATE_UNICODE_ENVIRONMENT, environment, folder.c_str(), &startup, &process);
        DestroyEnvironmentBlock(environment);
        if (!started) return {};
    }
    CloseHandle(process.hThread);
    return Handle(process.hProcess);
}

bool launch(const RestartRequest& request, const wchar_t* executable, const wchar_t* arguments, bool wait) {
    const auto path = request.folder + executable;
    const auto child = start_in_session(path, L"\"" + path + L"\" " + arguments, request.folder, request.session);
    if (!child) return false;
    if (!wait) return true;
    DWORD exitCode{};
    return WaitForSingleObject(child.get(), 6000) == WAIT_OBJECT_0 && GetExitCodeProcess(child.get(), &exitCode) && exitCode == 0;
}

unsigned close_wallpaper(const std::wstring& folder) {
    const HWND controller = FindWindowW(controlClass, nullptr);
    if (!controller) return 0;
    DWORD pid{};
    GetWindowThreadProcessId(controller, &pid);
    const Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid));
    if (!process) return 0;
    const auto executable = folder + L"FW3Wallpaper.exe";
    std::wstring image(executable.size() + 1, L'\0');
    DWORD length = static_cast<DWORD>(image.size());
    if (!QueryFullProcessImageNameW(process.get(), 0, image.data(), &length) ||
        CompareStringOrdinal(image.c_str(), static_cast<int>(length), executable.c_str(), -1, TRUE) != CSTR_EQUAL)
        return 0;

    DWORD_PTR state{};
    if (!request(controller, Command::upgradeState, state) || state > (restoreWallpaper | restoreSettings)) {
        DWORD_PTR active{}, fullscreen{};
        if (!request(controller, Command::active, active))
            return closeFailed;
        request(controller, Command::fullscreenActive, fullscreen);
        DWORD settingsPid{};
        const auto settings = FindWindowW(settingsWindowClass, nullptr);
        GetWindowThreadProcessId(settings, &settingsPid);
        const bool wasFullscreen = fullscreen == TRUE;
        state = (active && !wasFullscreen ? restoreWallpaper : 0) |
            (wasFullscreen || (settingsPid == pid && IsWindowVisible(settings)) ? restoreSettings : 0);
    }
    // An idle controller was still explicitly open. Return to its settings after the upgrade.
    if (!state) state = restoreSettings;
    DWORD_PTR ignored{};
    request(controller, Command::quit, ignored);
    return WaitForSingleObject(process.get(), 5000) == WAIT_OBJECT_0 ? static_cast<unsigned>(state) : closeTimedOut;
}

unsigned close_in_client_session(DWORD session, const std::wstring& folder) {
    wchar_t module[32768]{}, temporary[MAX_PATH]{}, system[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(actionModule, module, ARRAYSIZE(module));
    if (!length || length >= ARRAYSIZE(module) || !GetSystemDirectoryW(system, ARRAYSIZE(system)) ||
        !GetTempFileNameW(folder.c_str(), L"wpr", 0, temporary)) return closeFailed;
    DWORD status = closeFailed;
    if (CopyFileW(module, temporary, FALSE)) {
        const std::wstring path = std::wstring(system) + L"\\rundll32.exe";
        const auto probe = start_in_session(path, L"\"" + path + L"\" \"" + temporary +
            L"\",WallpaperUpgradeProbe", folder, session);
        if (probe && WaitForSingleObject(probe.get(), 18000) == WAIT_OBJECT_0)
            GetExitCodeProcess(probe.get(), &status);
    }
    DeleteFileW(temporary);
    return status;
}
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) actionModule = module;
    return TRUE;
}

extern "C" __declspec(dllexport) void CALLBACK WallpaperUpgradeProbeW(HWND, HINSTANCE, PWSTR, int) {
    const auto folder = installed_folder();
    ExitProcess(folder.empty() ? closeFailed : close_wallpaper(folder));
}

extern "C" __declspec(dllexport) UINT __stdcall CloseRunningWallpaper(MSIHANDLE install) {
    const auto folder = property(install, L"INSTALLFOLDER");
    const auto trusted = installed_folder();
    if (trusted.empty() || CompareStringOrdinal(folder.c_str(), -1, trusted.c_str(), -1, TRUE) != CSTR_EQUAL)
        return ERROR_SUCCESS;
    DWORD session{};
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    unsigned state{};
    if (session) {
        state = close_wallpaper(folder);
    } else {
        const auto pid = property(install, L"CLIENTPROCESSID");
        wchar_t* end{};
        const auto clientPid = wcstoul(pid.c_str(), &end, 10);
        if (!clientPid || *end || !ProcessIdToSessionId(clientPid, &session) || !session) return ERROR_SUCCESS;
        if (GetFileAttributesW((folder + L"FW3Wallpaper.exe").c_str()) == INVALID_FILE_ATTRIBUTES) return ERROR_SUCCESS;
        state = close_in_client_session(session, folder);
    }
    if (!state) return ERROR_SUCCESS;
    if (state > (restoreWallpaper | restoreSettings))
        return report(install, L"FW3 Wallpaper could not close before installing the update.", ERROR_INSTALL_FAILURE);
    const auto restart = std::to_wstring(state) + L"|" + std::to_wstring(session) + L"|" + folder;
    if (MsiSetPropertyW(install, L"FW3WALLPAPER_RESTART", restart.c_str()) != ERROR_SUCCESS)
        return ERROR_INSTALL_FAILURE;
    return report(install, L"FW3 Wallpaper closed for the update.", ERROR_SUCCESS);
}

extern "C" __declspec(dllexport) UINT __stdcall RestartUpdatedWallpaper(MSIHANDLE install) {
    RestartRequest request;
    if (!request.load(property(install, L"FW3WALLPAPER_RESTART"))) return ERROR_SUCCESS;
    const wchar_t* args = request.state == (restoreWallpaper | restoreSettings) ? L"--resume-with-settings" :
        request.state & restoreWallpaper ? L"--resume-background" : L"";
    return report(install, launch(request, L"FW3Wallpaper.exe", args, false) ?
        L"FW3 Wallpaper restarted after the update." : L"FW3 Wallpaper could not be reopened after the update.", ERROR_SUCCESS);
}

extern "C" __declspec(dllexport) UINT __stdcall RestoreWallpaperAfterRollback(MSIHANDLE install) {
    RestartRequest request;
    if (!request.load(property(install, L"CustomActionData"))) return ERROR_SUCCESS;
    if (request.state & restoreWallpaper) launch(request, L"fw3wall.exe", L"start", true);
    if (request.state & restoreSettings) launch(request, L"fw3wall.exe", L"show", false);
    return ERROR_SUCCESS;
}
