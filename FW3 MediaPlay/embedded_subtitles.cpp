#include "embedded_subtitles.hpp"
#include "subtitle_text.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <memory>
#include <span>
#include <string_view>
#include <utility>

extern "C" {
#include <libavcodec/packet.h>
#include <libavformat/avformat.h>
#include <libavutil/mathematics.h>
}

namespace fw3::media {
namespace {
constexpr size_t textBudget = 32 * 1024 * 1024;
constexpr size_t fontBudget = 64 * 1024 * 1024;
constexpr size_t packetBatch = 64;
constexpr AVRational milliseconds{1, 1000};

std::wstring metadata(const AVDictionary* dictionary, const char* key) {
    const auto* entry = av_dict_get(dictionary, key, nullptr, 0);
    if (!entry) return {};
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, entry->value, -1, nullptr, 0);
    if (count <= 1 || count > 1024) return {};
    std::wstring result(static_cast<size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, entry->value, -1, result.data(), count);
    result.pop_back();
    for (auto& ch : result) {
        if (ch < L' ') ch = L' ';
    }
    return result;
}

struct InputCloser {
    void operator()(AVFormatContext* value) const noexcept { avformat_close_input(&value); }
};
struct PacketCloser {
    void operator()(AVPacket* value) const noexcept { av_packet_free(&value); }
};

bool is_font(const AVCodecParameters& codec, const AVDictionary* entries) {
    if (codec.codec_id == AV_CODEC_ID_TTF || codec.codec_id == AV_CODEC_ID_OTF) return true;
    const auto* name = av_dict_get(entries, "filename", nullptr, 0);
    if (!name) return false;
    const char* ext = std::strrchr(name->value, '.');
    return ext && (_stricmp(ext, ".ttf") == 0 || _stricmp(ext, ".otf") == 0 || _stricmp(ext, ".ttc") == 0);
}

std::string bytes(const uint8_t* data, int length) {
    return std::string(reinterpret_cast<const char*>(data), static_cast<size_t>(length));
}

using WebmBytes = std::span<const unsigned char>;
constexpr uint64_t segmentId = 0x18538067;

struct EbmlElement {
    uint64_t id;
    WebmBytes data;
};

bool take_ebml_number(WebmBytes& input, bool id, uint64_t& value, bool& unknownSize) noexcept {
    if (input.empty() || !input.front()) return false;
    unsigned marker = 0x80;
    size_t width = 1;
    while (!(input.front() & marker)) {
        marker >>= 1;
        ++width;
    }
    if (input.size() < width || (id && width > 4)) return false;
    value = id ? input.front() : input.front() & (marker - 1);
    for (const auto byte : input.subspan(1, width - 1)) value = (value << 8) | byte;
    unknownSize = !id && value == (uint64_t{1} << (7 * width)) - 1;
    input = input.subspan(width);
    return true;
}

std::optional<EbmlElement> take_ebml_element(WebmBytes& input, bool allowSegmentPrefix = false) noexcept {
    uint64_t id{}, length{};
    bool unknownSize{};
    if (!take_ebml_number(input, true, id, unknownSize) ||
        !take_ebml_number(input, false, length, unknownSize)) return {};
    if (unknownSize || length > input.size()) {
        if (!allowSegmentPrefix || id != segmentId) return {};
        length = input.size();
    }
    const auto data = input.first(static_cast<size_t>(length));
    input = input.subspan(data.size());
    return EbmlElement{id, data};
}

WebmBytes find_ebml_child(WebmBytes input, uint64_t id, bool allowSegmentPrefix = false) noexcept {
    while (const auto child = take_ebml_element(input, allowSegmentPrefix)) {
        if (child->id == id) return child->data;
    }
    return {};
}

uint64_t ebml_unsigned(WebmBytes input, uint64_t id) noexcept {
    const auto bytes = find_ebml_child(input, id);
    if (bytes.size() > sizeof(uint64_t)) return 0;
    uint64_t value{};
    for (const auto byte : bytes) value = (value << 8) | byte;
    return value;
}

bool ebml_text_is(WebmBytes input, std::string_view value) noexcept {
    return input.size() == value.size() && std::memcmp(input.data(), value.data(), value.size()) == 0;
}

std::optional<bool> webm_output_from_header(const std::filesystem::path& path) noexcept {
    // WebM muxers normally place Tracks before the first cluster. A bounded read avoids initializing FFmpeg.
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {};
    std::array<unsigned char, 4096> header;
    DWORD read{};
    const bool readOk = ReadFile(file, header.data(), static_cast<DWORD>(header.size()), &read, nullptr) != FALSE;
    CloseHandle(file);
    if (!readOk) return {};

    WebmBytes input{header.data(), read};
    const auto ebml = take_ebml_element(input);
    if (!ebml || ebml->id != 0x1a45dfa3 || !ebml_text_is(find_ebml_child(ebml->data, 0x4282), "webm")) return {};
    auto tracks = find_ebml_child(find_ebml_child(input, segmentId, true), 0x1654ae6b);
    WebmBytes videoTrack;
    while (!tracks.empty()) {
        const auto entry = take_ebml_element(tracks);
        if (!entry) return {};
        if (entry->id != 0xae) continue;
        const auto type = ebml_unsigned(entry->data, 0x83);
        if (!type) return {};
        if (type != 1) continue;
        if (!videoTrack.empty()) return {};
        videoTrack = entry->data;
    }
    const auto codec = find_ebml_child(videoTrack, 0x86);
    if (ebml_text_is(codec, "V_VP8") || ebml_text_is(codec, "V_VP9")) return false;
    if (!ebml_text_is(codec, "V_AV1")) return {};
    const auto picture = find_ebml_child(videoTrack, 0xe0);
    const auto width = ebml_unsigned(picture, 0xb0), height = ebml_unsigned(picture, 0xba);
    if (!width || !height || width > INT_MAX || height > INT_MAX) return {};
    if (width < 3840 && height < 2160) return false;
    const auto durationNs = ebml_unsigned(videoTrack, 0x23e383);
    constexpr auto at24Fps = 1000000000 / 24;
    // Preserve FFmpeg's rounded frame-rate decision near 24 fps and for unusual or absent durations.
    if (durationNs < 1000000 || durationNs > 60000000000 ||
        (durationNs >= at24Fps - 2000 && durationNs <= at24Fps + 2000)) return {};
    return durationNs < at24Fps;
}
}

bool webm_requires_window_output(const wchar_t* path) {
    try {
        const auto absolute = std::filesystem::absolute(path);
        const auto root = absolute.root_path();
        if (root.empty() || GetDriveTypeW(root.c_str()) != DRIVE_FIXED) return false;
        if (const auto fromHeader = webm_output_from_header(absolute)) return *fromHeader;
        const auto source = absolute.u8string();
        AVFormatContext* raw{};
        const auto* demuxer = av_find_input_format("matroska");
        if (!demuxer || avformat_open_input(&raw, reinterpret_cast<const char*>(source.c_str()), demuxer, nullptr) < 0)
            return false;
        const std::unique_ptr<AVFormatContext, InputCloser> format(raw);
        for (unsigned i = 0; i < format->nb_streams; ++i) {
            const auto& stream = *format->streams[i];
            const auto& codec = *stream.codecpar;
            if (codec.codec_type != AVMEDIA_TYPE_VIDEO || (stream.disposition & AV_DISPOSITION_ATTACHED_PIC)) continue;
            const auto rate = stream.avg_frame_rate;
            const bool sparse = rate.num > 0 && rate.den > 0 && av_q2d(rate) < 24.0;
            return !sparse && codec.codec_id == AV_CODEC_ID_AV1 && (codec.width >= 3840 || codec.height >= 2160);
        }
    } catch (...) {}
    return false;
}

SubtitleLoader::~SubtitleLoader() {
    {
        std::scoped_lock lock(mutex_);
        ++generation_;
        worker_.request_stop();
    }
    changed_.notify_one();
}

SubtitleLoader::Metadata SubtitleLoader::metadata_for(const wchar_t* path) noexcept {
    const auto* ext = std::wcsrchr(path, L'.');
    if (!ext) return Metadata::none;
    for (const auto* candidate : {L".mkv", L".mk3d", L".mka"}) {
        if (_wcsicmp(ext, candidate) == 0) return Metadata::matroska;
    }
    for (const auto* candidate : {L".mp4", L".m4v", L".mov", L".m4a", L".m4b"}) {
        if (_wcsicmp(ext, candidate) == 0) return Metadata::quickTime;
    }
    return Metadata::none;
}

void SubtitleLoader::start(HWND window, std::wstring path, Metadata metadata, SidecarMode sidecar) {
    std::scoped_lock lock(mutex_);
    next_ = Job{window, ++generation_, std::move(path), metadata, sidecar};
    ready_ = {};
    posted_ = false;
    if (!worker_.joinable()) worker_ = std::jthread([this](std::stop_token stop) { run(stop); });
    changed_.notify_one();
}

void SubtitleLoader::cancel() {
    std::scoped_lock lock(mutex_);
    ++generation_;
    next_.reset();
    ready_ = {};
    posted_ = false;
}

std::optional<SubtitleUpdate> SubtitleLoader::take(WPARAM generation) {
    std::scoped_lock lock(mutex_);
    if (generation != generation_ || !posted_) return std::nullopt;
    posted_ = false;
    return std::exchange(ready_, {});
}

void SubtitleLoader::publish(const Job& job, SubtitleUpdate update) {
    std::scoped_lock lock(mutex_);
    if (job.generation != generation_) return;
    if (!update.tracks.empty()) ready_.tracks = std::move(update.tracks);
    if (!update.fonts.empty()) ready_.fonts = std::move(update.fonts);
    if (!update.chapters.empty()) ready_.chapters = std::move(update.chapters);
    if (update.sidecar) ready_.sidecar = std::move(update.sidecar);
    for (auto& packet : update.packets) ready_.packets.push_back(std::move(packet));
    ready_.done |= update.done;
    if (!posted_) posted_ = PostMessageW(job.window, readyMessage_, job.generation, 0) != FALSE;
}

void SubtitleLoader::run(std::stop_token stop) {
    // Subtitle reads yield CPU and disk scheduling to the active media engine.
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
    while (!stop.stop_requested()) {
        Job job{};
        {
            std::unique_lock lock(mutex_);
            changed_.wait(lock, [&] { return stop.stop_requested() || next_.has_value(); });
            if (stop.stop_requested()) break;
            job = std::move(*next_);
            next_.reset();
        }
        SubtitleUpdate finished;
        try {
            if (job.sidecar == SidecarMode::adjacent) read_sidecars(job);
            else if (job.sidecar == SidecarMode::explicitFile) {
                auto source = read_ass_subtitle(job.path);
                if (auto track = Subtitles::prepare_ass(source.text, source.staticCues))
                    finished.sidecar.emplace(SubtitleUpdate::Sidecar{job.path, std::move(track)});
            }
        } catch (...) {}
        try { if (job.metadata != Metadata::none) read(job); } catch (...) {}
        finished.done = true;
        publish(job, std::move(finished));
    }
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
}

void SubtitleLoader::read_sidecars(const Job& job) {
    std::filesystem::path path(job.path);
    for (const auto* extension : {L".ass", L".ssa", L".smi", L".sami", L".srt", L".vtt"}) {
        if (job.generation != generation_) return;
        path.replace_extension(extension);
        auto source = read_ass_subtitle(path);
        if (auto track = Subtitles::prepare_ass(source.text, source.staticCues)) {
            SubtitleUpdate update;
            update.sidecar.emplace(SubtitleUpdate::Sidecar{path.wstring(), std::move(track)});
            publish(job, std::move(update));
            return;
        }
    }
}

void SubtitleLoader::read(const Job& job) {
    if (job.generation != generation_) return;
    const auto path = std::filesystem::absolute(job.path).u8string();
    const auto* demuxer = av_find_input_format(job.metadata == Metadata::matroska ? "matroska" : "mov");
    if (!demuxer) return;
    const auto name = reinterpret_cast<const char*>(path.c_str());
    AVFormatContext* raw = avformat_alloc_context();
    if (!raw) return;
    struct Interrupt { const std::atomic<WPARAM>& current; WPARAM expected; } context{generation_, job.generation};
    raw->interrupt_callback = {
        [](void* user) -> int {
            const auto& state = *static_cast<Interrupt*>(user);
            return state.current != state.expected;
        }, &context
    };
    if (avformat_open_input(&raw, name, demuxer, nullptr) < 0) return;
    const std::unique_ptr<AVFormatContext, InputCloser> format(raw);
    if (format->nb_chapters) {
        SubtitleUpdate chapterUpdate;
        constexpr unsigned maxChapters = 1024;
        const auto count = std::min(format->nb_chapters, maxChapters);
        chapterUpdate.chapters.reserve(count);
        for (unsigned i = 0; i < count; ++i) {
            const auto& chapter = *format->chapters[i];
            if (chapter.start == AV_NOPTS_VALUE || chapter.time_base.num <= 0 || chapter.time_base.den <= 0) continue;
            const auto start = av_rescale_q(chapter.start, chapter.time_base, milliseconds);
            if (start < 0 || start >= 999999999000LL) continue;
            auto label = metadata(chapter.metadata, "title");
            std::replace(label.begin(), label.end(), L'&', L'＆');
            chapterUpdate.chapters.push_back({start, std::move(label)});
        }
        std::stable_sort(chapterUpdate.chapters.begin(), chapterUpdate.chapters.end(),
            [](const Chapter& left, const Chapter& right) { return left.startMs < right.startMs; });
        if (!chapterUpdate.chapters.empty()) publish(job, std::move(chapterUpdate));
    }
    if (job.metadata != Metadata::matroska) return;
    SubtitleUpdate metadataUpdate;
    struct Stream { int track = -1; int order{}; bool plain{}; };
    std::vector<Stream> streams(format->nb_streams);
    size_t headerBytes{};
    for (unsigned i = 0; i < format->nb_streams; ++i) {
        auto& stream = *format->streams[i];
        stream.discard = AVDISCARD_ALL;
        const auto& codec = *stream.codecpar;
        if (codec.codec_type != AVMEDIA_TYPE_SUBTITLE || metadataUpdate.tracks.size() >= 256) continue;
        const bool ass = codec.codec_id == AV_CODEC_ID_ASS && codec.extradata_size > 0 && codec.extradata;
        const bool plain = codec.codec_id == AV_CODEC_ID_SUBRIP || codec.codec_id == AV_CODEC_ID_TEXT;
        if (!ass && !plain) continue;
        const auto headerSize = ass ? static_cast<size_t>(codec.extradata_size) : subtitle_ass_header().size();
        if (headerSize > textBudget - headerBytes) continue;
        stream.discard = AVDISCARD_DEFAULT;
        const size_t index = metadataUpdate.tracks.size();
        streams[i] = {static_cast<int>(index), 0, plain};
        std::wstring title = metadata(stream.metadata, "title");
        const auto language = metadata(stream.metadata, "language");
        if (title.empty()) title = plain ? L"SRT" : L"ASS / SSA";
        if (!language.empty() && language != L"und") title += L" (" + language + L")";
        std::replace(title.begin(), title.end(), L'&', L'＆'); // Keep native menu mnemonics out of file metadata.
        auto header = ass ? bytes(codec.extradata, codec.extradata_size) : std::string(subtitle_ass_header());
        headerBytes += header.size();
        metadataUpdate.tracks.push_back({std::to_wstring(index + 1) + L". " + title, std::move(header),
                                         (stream.disposition & AV_DISPOSITION_DEFAULT) != 0, plain, {}});
    }
    if (metadataUpdate.tracks.empty()) return;
    size_t fontBytes{};
    for (unsigned i = 0; i < format->nb_streams; ++i) {
        const auto& stream = *format->streams[i];
        const auto& codec = *stream.codecpar;
        if (codec.codec_type != AVMEDIA_TYPE_ATTACHMENT || !codec.extradata || codec.extradata_size <= 0 ||
            !is_font(codec, stream.metadata) || static_cast<size_t>(codec.extradata_size) > fontBudget - fontBytes) continue;
        const auto* filename = av_dict_get(stream.metadata, "filename", nullptr, 0);
        metadataUpdate.fonts.push_back({filename ? filename->value : "embedded-font",
                                       bytes(codec.extradata, codec.extradata_size)});
        fontBytes += static_cast<size_t>(codec.extradata_size);
    }
    publish(job, std::move(metadataUpdate));

    const std::unique_ptr<AVPacket, PacketCloser> packet(av_packet_alloc());
    if (!packet) return;
    const auto start = format->start_time == AV_NOPTS_VALUE ? 0
        : av_rescale_q(format->start_time, AV_TIME_BASE_Q, milliseconds);
    size_t remaining = textBudget - headerBytes;
    SubtitleUpdate update;
    auto lastUpdate = std::chrono::steady_clock::now();
    bool firstPacket = true;
    while (job.generation == generation_ && av_read_frame(format.get(), packet.get()) >= 0) {
        if (static_cast<size_t>(packet->stream_index) >= streams.size()) {
            av_packet_unref(packet.get());
            continue;
        }
        auto& source = streams[static_cast<size_t>(packet->stream_index)];
        if (source.track >= 0 && packet->pts != AV_NOPTS_VALUE && packet->size > 0 &&
            static_cast<size_t>(packet->size) <= remaining) {
            const auto& stream = *format->streams[packet->stream_index];
            auto text = bytes(packet->data, packet->size);
            if (source.plain) {
                text = std::to_string(source.order++) + ",0,Default,,0,0,0,," + subtitle_ass_text(text);
            }
            const auto cueStart = av_rescale_q(packet->pts, stream.time_base, milliseconds) - start;
            const auto duration = av_rescale_q(packet->duration, stream.time_base, milliseconds);
            if (text.size() <= remaining && cueStart > -86400000 && cueStart < 8640000000LL) {
                remaining -= text.size();
                update.packets.push_back({static_cast<size_t>(source.track), {cueStart, duration > 0 ? duration : 2000, std::move(text)}});
            }
            const auto now = std::chrono::steady_clock::now();
            if (!update.packets.empty() && (firstPacket || update.packets.size() >= packetBatch ||
                now - lastUpdate > std::chrono::milliseconds(50))) {
                publish(job, std::exchange(update, {}));
                lastUpdate = now;
                firstPacket = false;
            }
        }
        av_packet_unref(packet.get());
    }
    if (!update.packets.empty()) publish(job, std::move(update));
}

}

