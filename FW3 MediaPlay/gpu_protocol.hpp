#pragma once
#include <windows.h>
#include <array>

namespace fw3::media::gpu {
// V1, inherited NT handles only. Presenter owns key 0, worker owns key 1.
// Each request names the newer endpoint. Reset invalidates proxies and hints.
enum Index { first, second, output, done, stop, parent, request0, request1, reset, count };
using Handles=std::array<HANDLE,count>;
inline constexpr wchar_t command[]=L"interpolate-d3d11-v1";
}
