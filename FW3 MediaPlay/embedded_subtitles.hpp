#pragma once

#include "subtitles.hpp"

#include <windows.h>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace fw3::media {

inline constexpr UINT subtitles_ready_message = WM_APP + 2;
inline constexpr UINT external_subtitle_ready_message = WM_APP + 7;

struct EmbeddedCue {
    long long start{}, duration{};
    std::string ass;
};

struct EmbeddedTrack {
    std::wstring name;
    std::string header;
    bool preferred{};
    bool staticCues{};
    std::vector<EmbeddedCue> cues;
};

struct SubtitleFont {
    std::string name;
    std::string bytes;
};

struct Chapter {
    long long startMs{};
    std::wstring title;
};

bool webm_requires_window_output(const wchar_t* path);

struct SubtitleUpdate {
    struct Packet { size_t track; EmbeddedCue cue; };
    struct Sidecar { std::wstring path; std::unique_ptr<Subtitles::PreparedTrack> track; };
    std::vector<EmbeddedTrack> tracks;
    std::vector<SubtitleFont> fonts;
    std::vector<Chapter> chapters;
    std::vector<Packet> packets;
    std::optional<Sidecar> sidecar;
    bool done{};
};

class SubtitleLoader final {
public:
    enum class SidecarMode { none, adjacent, explicitFile };
    enum class Metadata { none, matroska, quickTime };
    explicit SubtitleLoader(UINT readyMessage = subtitles_ready_message) noexcept : readyMessage_(readyMessage) {}
    ~SubtitleLoader();
    SubtitleLoader(const SubtitleLoader&) = delete;
    SubtitleLoader& operator=(const SubtitleLoader&) = delete;

    static Metadata metadata_for(const wchar_t* path) noexcept;
    void start(HWND window, std::wstring path, Metadata metadata, SidecarMode sidecar);
    void cancel();
    std::optional<SubtitleUpdate> take(WPARAM generation);

private:
    struct Job {
        HWND window;
        WPARAM generation;
        std::wstring path;
        Metadata metadata;
        SidecarMode sidecar;
    };
    void run(std::stop_token stop);
    void read(const Job& job);
    void read_sidecars(const Job& job);
    void publish(const Job& job, SubtitleUpdate update);

    const UINT readyMessage_;
    std::atomic<WPARAM> generation_{0};
    std::mutex mutex_;
    std::condition_variable changed_;
    std::optional<Job> next_;
    SubtitleUpdate ready_;
    bool posted_{};
    std::jthread worker_;
};

}

