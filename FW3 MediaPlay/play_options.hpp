#pragma once

#include <optional>
#include <string_view>

namespace fw3::media {

inline constexpr const wchar_t* qualityNames[]={L"off",L"natural",L"anime4k",L"cunny",L"fsr"};
inline constexpr const wchar_t* flowNames[]={L"auto",L"50",L"75",L"100"};
inline constexpr unsigned flowValues[]={0,50,75,100};
inline std::optional<unsigned> flow_mode(std::wstring_view value){
    for(unsigned i=0;i<4;i++)if(value==flowNames[i])return i;
    return {};
}
struct PlayOptions {
    const wchar_t* subtitle{};
    const wchar_t* audioOutput{};
    std::optional<unsigned> quality,flow;
    std::optional<bool> interpolation;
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
        else if(option==L"--quality"&&!result.quality){
            for(unsigned i=0;i<5;i++)if(std::wstring_view(value)==qualityNames[i])result.quality=i;
            if(!result.quality)return {};
        }else if(option==L"--flow-scale"&&!result.flow){
            result.flow=flow_mode(value);
            if(!result.flow)return {};
        }else if(option==L"--interpolation"&&!result.interpolation){
            if(std::wstring_view(value)==L"on")result.interpolation=true;
            else if(std::wstring_view(value)==L"off")result.interpolation=false;
            else return {};
        }else return {};
    }
    return result;
}

}
