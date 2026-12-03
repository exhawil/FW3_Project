#pragma once

#include <windows.h>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct ass_library;
struct ass_renderer;
struct ass_track;

namespace fw3::media {

struct EmbeddedCue;
struct EmbeddedTrack;
struct SubtitleFont;

class Subtitles final {
    struct CueSpan { std::int64_t start, end; };

public:
    class PreparedTrack final {
    public:
        ~PreparedTrack();
        PreparedTrack(const PreparedTrack&) = delete;
        PreparedTrack& operator=(const PreparedTrack&) = delete;

    private:
        friend class Subtitles;
        PreparedTrack() = default;
        ass_library* library_{};
        ass_track* track_{};
        std::vector<CueSpan> spans_;
        std::vector<std::int64_t> boundaries_;
    };

    Subtitles() = default;
    ~Subtitles();
    Subtitles(const Subtitles&) = delete;
    Subtitles& operator=(const Subtitles&) = delete;

    static std::unique_ptr<PreparedTrack> prepare_ass(std::string& text, bool staticCues);
    bool use_prepared(PreparedTrack& prepared);
    bool load_embedded(const EmbeddedTrack& track, const std::vector<SubtitleFont>& fonts);
    void append(const EmbeddedCue& cue);
    void hide() const noexcept;
    void clear() noexcept;
    void reset() noexcept;
    [[nodiscard]] bool loaded() const noexcept { return track_ != nullptr; }
    UINT display(HWND parent, HWND video, double seconds, double playbackRate, bool force = false);

private:
    bool initialize();
    bool prepare_bitmap(int width, int height);
    static CueSpan cue_span(std::int64_t start, std::int64_t duration) noexcept;
    static std::vector<CueSpan> make_spans(const ass_track& track, std::vector<std::int64_t>* boundaries);
    void include_span(CueSpan span);

    ass_library* library_{};
    ass_renderer* renderer_{};
    ass_track* track_{};
    std::vector<CueSpan> cueSpans_;
    std::vector<std::int64_t> cueBoundaries_;
    HWND overlay_{};
    HDC bitmapDc_{};
    HBITMAP bitmap_{}, oldBitmap_{};
    DWORD* pixels_{};
    int capacityWidth_{}, capacityHeight_{}, videoWidth_{}, videoHeight_{};
    bool embeddedFonts_{}, embeddedStaticCues_{};
};

}

