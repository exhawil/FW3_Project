#pragma once

#include <windows.h>

namespace fw3::guard {
inline constexpr wchar_t dashboardWindowClass[] = L"FW3Guard.Window";
inline constexpr UINT showDashboard = WM_APP + 2;
inline constexpr UINT closeDashboard = WM_APP + 3;
inline constexpr UINT newApplication = WM_APP + 49;
inline constexpr UINT refreshKakaoBanner = WM_APP + 8;
} // namespace fw3::guard
