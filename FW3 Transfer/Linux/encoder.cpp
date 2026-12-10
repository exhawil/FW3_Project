#include "host.hpp"

#include <algorithm>
#include <iostream>
#include <thread>
#include <spa/param/video/raw.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/error.h>
#include <libavutil/hwcontext.h>
#include <libavutil/log.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

namespace fw3::transfer::linux_host {
namespace {

void check(int result, const char* action) {
    if (result >= 0) return;
    char error[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(result, error, sizeof(error));
    throw std::runtime_error(std::string(action) + ": " + error);
}

template<class T, void (*Free)(T**)>
using AvHandle = std::unique_ptr<T, decltype([](T* value) { Free(&value); })>;

AVPixelFormat pixel_format(unsigned format) {
    switch (format) {
    case SPA_VIDEO_FORMAT_BGRx: return AV_PIX_FMT_BGR0;
    case SPA_VIDEO_FORMAT_BGRA: return AV_PIX_FMT_BGRA;
    case SPA_VIDEO_FORMAT_RGBx: return AV_PIX_FMT_RGB0;
    case SPA_VIDEO_FORMAT_RGBA: return AV_PIX_FMT_RGBA;
    default: throw std::runtime_error("Unsupported PipeWire pixel format");
    }
}
}

struct Encoder::State {
    AvHandle<AVCodecContext, avcodec_free_context> codec;
    AvHandle<AVFrame, av_frame_free> frame{av_frame_alloc()};
    AvHandle<AVPacket, av_packet_free> packet{av_packet_alloc()};
    AvHandle<AVFrame, av_frame_free> surface;
    AvHandle<AVFrame, av_frame_free> mapping;
    SwsContext* scaler{};
    std::int64_t nextFrame{};
    ~State() { sws_freeContext(scaler); }
    void open(Dimensions size, unsigned rate, const char* name, AVPixelFormat format, bool hardware, unsigned fps);
};

void Encoder::State::open(Dimensions size, unsigned rate, const char* name, AVPixelFormat format, bool hardware, unsigned fps) {
    auto& s = *this;
    const auto* encoder = avcodec_find_encoder_by_name(name);
    if (!encoder) throw std::runtime_error(std::string("FFmpeg encoder unavailable: ") + name);
    s.codec.reset(avcodec_alloc_context3(encoder));
    if (!s.codec || !s.frame || !s.packet) throw std::bad_alloc();
    s.codec->width = static_cast<int>(size.width);
    s.codec->height = static_cast<int>(size.height);
    s.codec->pix_fmt = hardware ? AV_PIX_FMT_VAAPI : format;
    s.codec->time_base = AVRational{1, static_cast<int>(fps)};
    s.codec->framerate = AVRational{static_cast<int>(fps), 1};
    s.codec->gop_size = 120;
    s.codec->max_b_frames = 0;
    s.codec->bit_rate = std::max(128'000u, remote::video_bitrate(rate, size.width, size.height));
    s.codec->rc_max_rate = s.codec->bit_rate;
    s.codec->rc_buffer_size = static_cast<int>(s.codec->bit_rate / 6);
    s.codec->color_range = AVCOL_RANGE_MPEG;
    s.codec->colorspace = AVCOL_SPC_BT709;
    s.codec->color_primaries = AVCOL_PRI_BT709;
    s.codec->color_trc = AVCOL_TRC_BT709;
    if (hardware) {
        AVBufferRef* raw{};
        check(av_hwdevice_ctx_create(&raw, AV_HWDEVICE_TYPE_VAAPI, nullptr, nullptr, 0), "Cannot open the VA-API device");
        AvHandle<AVBufferRef, av_buffer_unref> device(raw);
        s.codec->hw_frames_ctx = av_hwframe_ctx_alloc(device.get());
        if (!s.codec->hw_frames_ctx) throw std::bad_alloc();
        auto& frames = *reinterpret_cast<AVHWFramesContext*>(s.codec->hw_frames_ctx->data);
        frames.format = AV_PIX_FMT_VAAPI;
        frames.sw_format = format;
        frames.width = s.codec->width;
        frames.height = s.codec->height;
        check(av_hwframe_ctx_init(s.codec->hw_frames_ctx), "Cannot allocate VA-API frames");
        check(av_opt_set_int(s.codec->priv_data, "async_depth", 1, 0), "Cannot set VA-API encoding depth");
        s.surface.reset(av_frame_alloc());
        if (!s.surface) throw std::bad_alloc();
        s.mapping.reset(av_frame_alloc());
        if (!s.mapping) throw std::bad_alloc();
    } else {
        const bool hevc = format == AV_PIX_FMT_YUV444P;
        check(av_opt_set(s.codec->priv_data, "preset", "ultrafast", 0), "Cannot set the video encoder preset");
        check(av_opt_set(s.codec->priv_data, "tune", "zerolatency", 0), "Cannot set the low-latency mode");
        check(av_opt_set(s.codec->priv_data, hevc ? "x265-params" : "x264-params",
                         hevc ? "repeat-headers=1:annexb=1:log-level=error:frame-threads=1:pools=2"
                              : "repeat-headers=1:annexb=1", 0), "Cannot set Annex B");
    }
    check(avcodec_open2(s.codec.get(), encoder, nullptr), "Cannot open the video encoder");
    s.frame->format = format;
    s.frame->width = s.codec->width;
    s.frame->height = s.codec->height;
    check(av_frame_get_buffer(s.frame.get(), 32), "Cannot allocate the encoding frame");
    std::clog << "Video encoder " << name << " · " << size.width << 'x' << size.height << '\n';
}

Encoder::Encoder(Dimensions size, unsigned rate, remote::Codec codec, unsigned fps) {
    av_log_set_level(AV_LOG_ERROR);
    const bool hevc = codec == remote::Codec::hevc;
    if (!hevc) {
        auto hardware = std::make_unique<State>();
        try {
            hardware->open(size, rate, "h264_vaapi", AV_PIX_FMT_NV12, true, fps);
            state_ = std::move(hardware);
            return;
        } catch (const std::runtime_error& error) {
            std::clog << "VA-API H.264 unavailable: " << error.what() << '\n';
        }
    }
    state_ = std::make_unique<State>();
    state_->open(size, rate, hevc ? "libx265" : "libx264", hevc ? AV_PIX_FMT_YUV444P : AV_PIX_FMT_YUV420P, false, fps);
}

Encoder::~Encoder() = default;

std::span<const char> Encoder::encode(const Frame& frame) {
    auto& s = *state_;
    const auto sourceFormat = pixel_format(frame.format);
    if (!s.scaler) {
        s.scaler = sws_alloc_context();
        if (!s.scaler) throw std::runtime_error("Cannot initialize the pixel converter");
        s.scaler->flags = SWS_FAST_BILINEAR;
        s.scaler->threads = s.frame->width * s.frame->height > 1920 * 1080
            ? static_cast<int>(std::clamp(std::thread::hardware_concurrency() / 2, 1u, 4u)) : 1;
    }
    AVFrame* converted = s.frame.get();
    if (s.surface) {
        av_frame_unref(s.surface.get());
        check(av_hwframe_get_buffer(s.codec->hw_frames_ctx, s.surface.get(), 0), "Cannot acquire a VA-API frame");
        if (s.mapping) {
            s.mapping->format = s.frame->format;
            if (av_hwframe_map(s.mapping.get(), s.surface.get(),
                    AV_HWFRAME_MAP_WRITE | AV_HWFRAME_MAP_OVERWRITE | AV_HWFRAME_MAP_DIRECT) >= 0)
                converted = s.mapping.get();
            else s.mapping.reset();
        }
    }
    if (converted == s.frame.get()) check(av_frame_make_writable(converted), "Cannot write the encoding frame");
    AVFrame source{};
    source.data[0] = const_cast<std::uint8_t*>(frame.pixels.data());
    source.linesize[0] = static_cast<int>(frame.stride);
    source.width = static_cast<int>(frame.size.width);
    source.height = static_cast<int>(frame.size.height);
    source.format = sourceFormat;
    source.colorspace = AVCOL_SPC_RGB;
    source.color_range = AVCOL_RANGE_JPEG;
    source.color_primaries = AVCOL_PRI_BT709;
    source.color_trc = AVCOL_TRC_BT709;
    converted->colorspace = AVCOL_SPC_BT709;
    converted->color_range = AVCOL_RANGE_MPEG;
    converted->color_primaries = AVCOL_PRI_BT709;
    converted->color_trc = AVCOL_TRC_BT709;
    check(sws_scale_frame(s.scaler, converted, &source), "Cannot convert the desktop frame");
    AVFrame* input = s.frame.get();
    if (s.surface) {
        if (converted == s.mapping.get())
            av_frame_unref(s.mapping.get());
        else check(av_hwframe_transfer_data(s.surface.get(), s.frame.get(), 0), "Cannot upload the desktop frame");
        input = s.surface.get();
    }
    input->pts = s.nextFrame++;
    av_packet_unref(s.packet.get());
    check(avcodec_send_frame(s.codec.get(), input), "Cannot submit the desktop frame");
    const auto result = avcodec_receive_packet(s.codec.get(), s.packet.get());
    if (result == AVERROR(EAGAIN)) return {};
    check(result, "Cannot encode the desktop frame");
    return {reinterpret_cast<const char*>(s.packet->data), static_cast<std::size_t>(s.packet->size)};
}

} // namespace fw3::transfer::linux_host
