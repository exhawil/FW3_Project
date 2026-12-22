#pragma once
#include <windows.h>
#include <string>

namespace edit::live {
inline constexpr UINT frame=WM_APP+4;
inline constexpr wchar_t ready[]=L"FW3.ImageEdit.LiveReady";
inline std::wstring mapping(DWORD pid,size_t bytes) {
    return L"Local\\FW3.ImageEdit."+std::to_wstring(pid)+L"."+std::to_wstring(bytes);
}
}
