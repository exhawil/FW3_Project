#pragma once
#include <windows.h>
#include <string>

namespace fw3::media {
constexpr UINT mpv_downloading = WM_APP + 60;
constexpr UINT mpv_ready = WM_APP + 61;
constexpr UINT mpv_wakeup = WM_APP + 62;
HANDLE prepare_audio_tool(std::wstring& path);
HMODULE load_mpv(HWND owner);
}
