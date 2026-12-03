#pragma once
#include <string_view>

namespace imageview {
inline constexpr std::wstring_view imageExtensions[] = {
    L".jpg", L".jpeg", L".jpe", L".jfif", L".png", L".bmp", L".dib", L".gif",
    L".tif", L".tiff", L".ico", L".jxr", L".wdp", L".webp", L".heic", L".heif", L".avif",
};
inline constexpr std::wstring_view archiveExtensions[] = {L".zip", L".cbz", L".7z", L".rar", L".z01", L".z001"};
}
