#pragma once

#include <windows.h>
#include <filesystem>
#include <string>
#include <string_view>

namespace fw3::media {

enum class SubtitleType { unknown, ass, text, sami };

inline SubtitleType subtitle_type(std::wstring_view path) noexcept {
    const auto dot = path.find_last_of(L".\\/");
    if (dot == std::wstring_view::npos || path[dot] != L'.') return SubtitleType::unknown;
    const auto extension = path.substr(dot);
    const auto is = [&](std::wstring_view other) {
        return CompareStringOrdinal(extension.data(), static_cast<int>(extension.size()),
                                    other.data(), static_cast<int>(other.size()), TRUE) == CSTR_EQUAL;
    };
    if (is(L".ass") || is(L".ssa")) return SubtitleType::ass;
    if (is(L".smi") || is(L".sami")) return SubtitleType::sami;
    if (is(L".srt") || is(L".vtt")) return SubtitleType::text;
    return SubtitleType::unknown;
}

inline bool is_subtitle_path(std::wstring_view path) noexcept {
    return subtitle_type(path) != SubtitleType::unknown;
}
struct AssSubtitle {
    std::string text;
    bool staticCues{};
};
AssSubtitle read_ass_subtitle(const std::filesystem::path& path);
std::string_view subtitle_ass_header() noexcept;
std::string subtitle_ass_text(std::string_view text);

}

