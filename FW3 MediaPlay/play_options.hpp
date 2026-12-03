#pragma once

#include <optional>
#include <string_view>

namespace fw3::media {

struct PlayOptions {
    const wchar_t* subtitle{};
    const wchar_t* audioOutput{};
};

inline std::optional<PlayOptions> parse_play_options(int count, wchar_t* const* args) noexcept {
    if (count < 0 || count % 2 != 0) return {};
    PlayOptions result;
    for (int index = 0; index < count; index += 2) {
        const std::wstring_view option = args[index];
        const auto value = args[index + 1];
        if (!*value) return {};
        if (option == L"--subtitle" && !result.subtitle) result.subtitle = value;
        else if (option == L"--audio-output" && !result.audioOutput) result.audioOutput = value;
        else return {};
    }
    return result;
}

}
