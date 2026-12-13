#pragma once
#include "mpv_engine.hpp"

namespace fw3::media {
struct VideoQuality {
    unsigned scale{},noise{};
    bool deband{};
    bool enabled() const { return scale||noise||deband; }
    bool operator==(const VideoQuality&) const = default;
};
inline constexpr const wchar_t* scales[]={L"기본",L"실사 · EWA Lanczos",L"애니메이션 · Anime4K",L"부드러운 확대 · CuNNy Fast Soft",L"윤곽 확대 · AMD FSR 1.1"};
inline constexpr const wchar_t* strengths[]={L"끄기",L"약하게",L"보통",L"강하게"};
class QualityFilter {
public:
    bool apply(MpvEngine&,VideoQuality);
    std::wstring description() const;
    bool failed() const { return failed_; }
private:
    VideoQuality active_{};
    bool failed_{};
    std::string scale_,chroma_,anti_,grain_;
};
}
