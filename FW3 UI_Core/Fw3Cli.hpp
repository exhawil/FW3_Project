#pragma once
#include "Fw3AppLaunch.hpp"
#include <shlobj.h>

namespace fw3::cli {
struct Program {
    const wchar_t* id;
    const wchar_t* folder;
    const wchar_t* file;
    const wchar_t* windowFile;
    bool perUser = false;
};

inline constexpr Program imageEdit{L"imageedit", L"FW3 ImageEdit", L"fw3imgedit.exe", L"FW3ImageEdit.exe"};
inline constexpr Program imageView{L"imageview", L"FW3 ImageView", L"fw3image.exe", L"FW3ImageView.exe"};
inline constexpr Program textView{L"textview", L"FW3 Document Edit", L"fw3text.exe", L"FW3DocumentEdit.exe"};
inline constexpr Program mediaPlay{L"mediaplay", L"FW3 MediaPlay", L"fw3media.exe", L"FW3MediaPlay.exe"};
inline constexpr Program mailClient{L"mailclient", L"FW3 MailClient", L"fw3mail.exe", L"FW3MailClient.exe"};
inline constexpr Program compress{L"compress", L"FW3 Compress", L"fw3.exe", L"FW3Compress.exe"};
inline constexpr Program mailWindow{mailClient.id, mailClient.folder, mailClient.windowFile, mailClient.windowFile};
inline constexpr Program catalog[]{
    {L"appplayer", L"Programs\\FW3 App Player", L"fw3player.exe", L"FW3AppPlayer.exe", true},
    compress,
    {L"design", L"FW3 Design", L"fw3design-cli.exe", L"FW3Design.exe"},
    {L"docedit", L"FW3 Document Edit", L"fw3docedit.exe", L"FW3DocumentEdit.exe"},
    {L"guard", L"FW3 Guard", L"fw3guard.exe", L"FW3GuardApp.exe", true},
    imageEdit,
    imageView,
    mailClient,
    mediaPlay,
    {L"nexusserver", L"FW3 Nexus Server", L"fw3nexusctl.exe", L"FW3NexusServer.exe"},
    {L"search", L"FW3 Search", L"fw3search-cli.exe", L"FW3Search.exe"},
    {L"systeminfo", L"FW3 SystemInfo", L"fw3sysinfo.exe", L"FW3SystemInfo.exe"},
    textView,
    {L"transfer", L"FW3 Transfer", L"fw3lan.exe", L"FW3Transfer.exe"},
    {L"wallpaper", L"FW3 Wallpaper", L"fw3wall.exe", L"FW3Wallpaper.exe"},
    {L"wsl2", L"FW3 WSL2", L"fw3wsl.exe", L"FW3WSL2.exe"}
};

inline const Program* lookup(const wchar_t* id) noexcept {
    for (const auto& app : catalog)
        if (!_wcsicmp(id,app.id)) return &app;
    return nullptr;
}

inline std::filesystem::path installed_path(const Program& program) {
    // Prefer the integrated document tools. Keep support for standalone TextView.
    const auto folderId = program.perUser ? FOLDERID_LocalAppData : FOLDERID_ProgramFilesX64;
    PWSTR folder{};
    if (SUCCEEDED(SHGetKnownFolderPath(folderId,KF_FLAG_DONT_VERIFY,nullptr,&folder))) {
        std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> storage(folder,CoTaskMemFree);
        auto path = std::filesystem::path(folder) / program.folder / program.file;
        std::error_code error;
        if (std::filesystem::is_regular_file(path,error)) return path;
        if (std::wstring_view(program.id) == textView.id) {
            path = std::filesystem::path(folder) / L"FW3 TextView" / program.file;
            if (std::filesystem::is_regular_file(path,error)) return path;
        }
    }
    return app::registered_path(program.file,program.perUser ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE);
}

inline std::filesystem::path companion(const Program& program) {
    // Co-packaged tools use the same protocol version as their caller.
    auto sibling = app::sibling_path(program.file);
    if (!sibling.empty()) return sibling;
    return installed_path(program);
}
}
