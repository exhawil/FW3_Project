#pragma once
#include "model.hpp"
#include <cctype>

namespace ai {
inline void geometry(Features& x, unsigned w, unsigned h, bool external) {
    x[0] = external;
    if (!w || !h) return;
    x[1] = 1;
    x[2] = std::min(w, 1024u) / 1024.f;
    x[3] = std::min(h, 1024u) / 1024.f;
    x[4] = std::min(float(w) / h, 10.f) / 10.f;
    x[5] = w < 48 || h < 20;
    x[6] = w == h;
    x[7] = (w == 468 && h == 60) || (w == 728 && h == 90) || (w == 300 && (h == 250 || h == 600)) ||
           (w == 160 && h == 600) || (w == 320 && (h == 50 || h == 100)) || (w == 970 && (h == 90 || h == 250));
}
inline constexpr std::array<std::string_view, 24> terms{
    "url*ad",    "url*ads",    "url*advertising", "url*sponsor", "url*banner", "url*banners",
    "url*logo",  "url*icon",   "url*button",      "url*images",  "url*home",   "url*about",
    "ancurl*ad", "ancurl*ads", "ancurl*click",    "ancurl*home", "alt*ad",     "alt*banner",
    "alt*click", "alt*here",   "alt*free",        "alt*logo",    "alt*home",   "alt*download"};
inline void words(Features& x, std::string_view text, unsigned first, unsigned last) {
    auto alnum = [](unsigned char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
    while (!text.empty()) {
        if (!alnum(text.front())) {
            text.remove_prefix(1);
            continue;
        }
        size_t end = 1;
        while (end < text.size() && alnum(text[end]))
            ++end;
        auto word = text.substr(0, end);
        if (word == "advertisement" || word == "sponsored" || word == "adslot" || word == "adserver") word = "ad";
        for (unsigned i = first; i < last; ++i)
            if (word == terms[i].substr(terms[i].find('*') + 1)) x[8 + i] = 1;
        text.remove_prefix(end);
    }
}
// Use only local binary features. Never send page text to the model worker.
inline void image_label(Features& x, std::string_view text) {
    for (auto phrase : {"광고 없", "광고없", "광고 아", "광고가 아", "광고 차단", "광고차단", "광고 문의",
                        "광고 설정", "광고 제거", "스폰서 없", "ad-free", "ad free", "not an ad", "not sponsored",
                        "ad settings", "ad blocker", "skip ad", "close ad", "광고 닫기", "광고 건너뛰기"})
        if (text.find(phrase)!=text.npos) return;
    words(x,text,16,24);
    if (text=="ads" || text=="promotion" || text=="paid partnership" ||
        text=="광고" || text=="스폰서" || text=="스폰서 제공" || text=="유료광고" ||
        text.starts_with("[광고]") || text.starts_with("광고 이미지") || text.starts_with("광고 배너") ||
        text.starts_with("스폰서 콘텐츠") || text.starts_with("유료 광고")) x[24]=1;
}
} // namespace ai
