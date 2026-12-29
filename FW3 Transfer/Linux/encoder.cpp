#include "host.hpp"

#include <algorithm>
#include <deque>
#include <iostream>
#include <iterator>
#include <thread>
#include <spa/param/video/raw.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/error.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_vaapi.h>
#include <libavutil/imgutils.h>
#include <libavutil/log.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
#include <va/va_vpp.h>
#include <va/va_drmcommon.h>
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

struct FrameStamp {
    Clock::time_point captured, started;
    unsigned sequence{};
};

AVFrame raw_source(const Frame& frame) {
    AVFrame source{};
    source.data[0] = const_cast<std::uint8_t*>(frame.data());
    source.linesize[0] = static_cast<int>(frame.stride);
    source.width = static_cast<int>(frame.size.width);
    source.height = static_cast<int>(frame.size.height);
    source.format = pixel_format(frame.format);
    source.colorspace = AVCOL_SPC_RGB;
    source.color_range = AVCOL_RANGE_JPEG;
    source.color_primaries = AVCOL_PRI_BT709;
    source.color_trc = AVCOL_TRC_BT709;
    return source;
}

void check_va(VAStatus status, const char* action) {
    if (status != VA_STATUS_SUCCESS)
        throw std::runtime_error(std::string(action) + ": " + vaErrorStr(status));
}

VASurfaceID surface_id(const AVFrame& frame) {
    return static_cast<VASurfaceID>(reinterpret_cast<std::uintptr_t>(frame.data[3]));
}

VADisplay va_display(const AVHWFramesContext& frames) {
    return static_cast<AVVAAPIDeviceContext*>(frames.device_ctx->hwctx)->display;
}

std::optional<std::uint64_t> native_rgb_modifier(const AVHWFramesContext& frames) {
    const auto display = va_display(frames);
    VASurfaceAttrib format{};
    format.type = VASurfaceAttribPixelFormat;
    format.flags = VA_SURFACE_ATTRIB_SETTABLE;
    format.value.type = VAGenericValueTypeInteger;
    format.value.value.i = VA_FOURCC_BGRX;
    VASurfaceID surface{};
    if (vaCreateSurfaces(display, VA_RT_FORMAT_RGB32, frames.width, frames.height, &surface, 1, &format, 1)
        != VA_STATUS_SUCCESS) return std::nullopt;
    VADRMPRIMESurfaceDescriptor exported{};
    const auto result = vaExportSurfaceHandle(display, surface, VA_SURFACE_ATTRIB_MEM_TYPE_DRM_PRIME_2,
        VA_EXPORT_SURFACE_READ_ONLY | VA_EXPORT_SURFACE_COMPOSED_LAYERS, &exported);
    vaDestroySurfaces(display, &surface, 1);
    if (result != VA_STATUS_SUCCESS) return std::nullopt;
    for (unsigned index = 0; index < exported.num_objects; ++index) close(exported.objects[index].fd);
    constexpr auto xrgb = VA_FOURCC('X', 'R', '2', '4');
    constexpr auto invalidModifier = (std::uint64_t{1} << 56) - 1;
    if (exported.num_objects != 1 || exported.num_layers != 1 || exported.layers[0].num_planes != 1 ||
        exported.layers[0].drm_format != xrgb || exported.objects[0].drm_format_modifier == invalidModifier)
        return std::nullopt;
    return exported.objects[0].drm_format_modifier;
}

class VideoProcessing {
public:
    VideoProcessing(AVBufferRef& encodeFrames, const AVFrame& source) {
        auto& output = *reinterpret_cast<AVHWFramesContext*>(encodeFrames.data);
        display_ = va_display(output);
        inputFrames_.reset(av_hwframe_ctx_alloc(output.device_ref));
        if (!inputFrames_) throw std::bad_alloc();
        auto& input = *reinterpret_cast<AVHWFramesContext*>(inputFrames_->data);
        input.format = AV_PIX_FMT_VAAPI;
        input.sw_format = static_cast<AVPixelFormat>(source.format);
        input.width = source.width;
        input.height = source.height;
        check(av_hwframe_ctx_init(inputFrames_.get()), "Allocate VA-API RGB input surfaces");
        for (auto& slot : slots_) {
            if (!slot.rgb || !slot.nv12) throw std::bad_alloc();
        }
        try {
            check_va(vaCreateConfig(display_, VAProfileNone, VAEntrypointVideoProc, nullptr, 0, &config_),
                     "Open VA-API video processing");
            check_va(vaCreateContext(display_, config_, output.width, output.height, VA_PROGRESSIVE, nullptr, 0, &context_),
                     "Create VA-API video processing context");
            check_va(vaCreateBuffer(display_, context_, VAProcPipelineParameterBufferType,
                                   sizeof(VAProcPipelineParameterBuffer), 1, nullptr, &parameters_),
                     "Allocate VA-API video processing parameters");
        } catch (...) {
            close();
            throw;
        }
    }
    ~VideoProcessing() { close(); }

    bool matches(const AVFrame& source) const {
        const auto& input = *reinterpret_cast<const AVHWFramesContext*>(inputFrames_->data);
        return source.width == input.width && source.height == input.height && source.format == input.sw_format;
    }
    bool pending() const { return pending_ != 0; }
    bool pending_dma() const { return pending() && bool(slots_[head_].dma); }
    bool ready_pair() const { return pending_ == slots_.size(); }
    Clock::time_point deadline() const {
        // Flush a lone update promptly when the desktop stops producing frames.
        return pending() ? slots_[head_].stamp.started + 33ms : Clock::time_point::max();
    }

    void submit(AVBufferRef& encodeFrames, const AVFrame& source, const Frame& frame, FrameStamp stamp) {
        auto& slot = slots_[(head_ + pending_) % slots_.size()];
        VASurfaceID input{};
        if (frame.dma) {
            input = import_surface(frame);
        } else {
            if (!slot.rgb->hw_frames_ctx)
                check(av_hwframe_get_buffer(inputFrames_.get(), slot.rgb.get(), 0), "Get VA-API RGB input surface");
            check(av_hwframe_transfer_data(slot.rgb.get(), &source, 0), "Upload desktop RGB surface");
            input = surface_id(*slot.rgb);
        }
        av_frame_unref(slot.nv12.get());
        check(av_hwframe_get_buffer(&encodeFrames, slot.nv12.get(), 0), "Get VA-API NV12 encode input");
        void* raw{};
        check_va(vaMapBuffer(display_, parameters_, &raw), "Map VA-API video processing parameters");
        auto& params = *static_cast<VAProcPipelineParameterBuffer*>(raw);
        params = {};
        params.surface = input;
        params.surface_color_standard = VAProcColorStandardSRGB;
        params.output_color_standard = VAProcColorStandardBT709;
        params.input_color_properties.color_range = VA_SOURCE_RANGE_FULL;
        params.output_color_properties.color_range = VA_SOURCE_RANGE_REDUCED;
        params.output_background_color = 0xff000000;
        check_va(vaUnmapBuffer(display_, parameters_), "Unmap VA-API video processing parameters");
        check_va(vaBeginPicture(display_, context_, surface_id(*slot.nv12)), "Begin GPU color conversion");
        slot.dma = frame.dma;
        const auto status = vaRenderPicture(display_, context_, &parameters_, 1);
        const auto ended = vaEndPicture(display_, context_);
        slot.stamp = stamp;
        ++pending_;
        check_va(status, "Render GPU color conversion");
        check_va(ended, "Submit GPU color conversion");
    }

    std::pair<AVFrame*, FrameStamp> receive() {
        auto& slot = slots_[head_];
        check_va(vaSyncSurface(display_, surface_id(*slot.nv12)), "Wait for GPU color conversion");
        slot.dma.reset();
        head_ = (head_ + 1) % slots_.size();
        --pending_;
        return {slot.nv12.get(), slot.stamp};
    }

private:
    struct Slot {
        AvHandle<AVFrame, av_frame_free> rgb{av_frame_alloc()}, nv12{av_frame_alloc()};
        std::shared_ptr<const DmaBuffer> dma;
        FrameStamp stamp;
    };
    struct ImportedSurface {
        std::weak_ptr<const DmaBuffer> dma;
        std::uint32_t offset{}, pitch{};
        VASurfaceID surface{VA_INVALID_ID};
    };

    VASurfaceID import_surface(const Frame& frame) {
        std::erase_if(imports_, [&](auto& imported) {
            if (!imported.dma.expired()) return false;
            vaDestroySurfaces(display_, &imported.surface, 1);
            return true;
        });
        for (const auto& imported : imports_)
            if (imported.dma.lock() == frame.dma && imported.offset == frame.dmaOffset && imported.pitch == frame.stride)
                return imported.surface;

        VADRMPRIMESurfaceDescriptor descriptor{};
        descriptor.fourcc = VA_FOURCC_BGRX;
        descriptor.width = frame.size.width;
        descriptor.height = frame.size.height;
        descriptor.num_objects = 1;
        descriptor.objects[0].fd = frame.dma->fd.get();
        descriptor.objects[0].size = frame.dma->size;
        descriptor.objects[0].drm_format_modifier = frame.dma->modifier;
        descriptor.num_layers = 1;
        descriptor.layers[0].drm_format = VA_FOURCC('X', 'R', '2', '4');
        descriptor.layers[0].num_planes = 1;
        descriptor.layers[0].offset[0] = frame.dmaOffset;
        descriptor.layers[0].pitch[0] = frame.stride;
        VASurfaceAttrib attributes[2]{};
        attributes[0].type = VASurfaceAttribMemoryType;
        attributes[0].flags = VA_SURFACE_ATTRIB_SETTABLE;
        attributes[0].value.type = VAGenericValueTypeInteger;
        attributes[0].value.value.i = VA_SURFACE_ATTRIB_MEM_TYPE_DRM_PRIME_2;
        attributes[1].type = VASurfaceAttribExternalBufferDescriptor;
        attributes[1].flags = VA_SURFACE_ATTRIB_SETTABLE;
        attributes[1].value.type = VAGenericValueTypePointer;
        attributes[1].value.value.p = &descriptor;
        imports_.push_back({frame.dma, frame.dmaOffset, frame.stride});
        auto& surface = imports_.back().surface;
        const auto status = vaCreateSurfaces(display_, VA_RT_FORMAT_RGB32, frame.size.width, frame.size.height,
                                             &surface, 1, attributes, 2);
        if (status != VA_STATUS_SUCCESS) {
            imports_.pop_back();
            check_va(status, "Import PipeWire DMA-BUF into VA-API");
        }
        return surface;
    }

    void close() noexcept {
        for (std::size_t i = 0; i < pending_; ++i)
            vaSyncSurface(display_, surface_id(*slots_[(head_ + i) % slots_.size()].nv12));
        if (parameters_ != VA_INVALID_ID) vaDestroyBuffer(display_, parameters_);
        if (context_ != VA_INVALID_ID) vaDestroyContext(display_, context_);
        if (config_ != VA_INVALID_ID) vaDestroyConfig(display_, config_);
        for (auto& imported : imports_) vaDestroySurfaces(display_, &imported.surface, 1);
    }
    VADisplay display_{};
    VAConfigID config_{VA_INVALID_ID};
    VAContextID context_{VA_INVALID_ID};
    VABufferID parameters_{VA_INVALID_ID};
    AvHandle<AVBufferRef, av_buffer_unref> inputFrames_;
    std::array<Slot, 2> slots_;
    std::vector<ImportedSurface> imports_;
    std::size_t head_{}, pending_{};
};
}

struct Encoder::State {
    AvHandle<AVCodecContext, avcodec_free_context> codec;
    AvHandle<AVFrame, av_frame_free> frame{av_frame_alloc()};
    AvHandle<AVPacket, av_packet_free> packet{av_packet_alloc()};
    AvHandle<AVFrame, av_frame_free> surface;
    AvHandle<AVFrame, av_frame_free> mapping;
    AvHandle<AVFrame, av_frame_free> rgbStaging;
    std::unique_ptr<VideoProcessing> vpp;
    bool useVideoProcessing{};
    bool overlapProcessing{}, reportedDma{};
    bool forceIdr{true};
    SwsContext* scaler{};
    std::int64_t nextFrame{};
    std::deque<std::pair<std::int64_t, FrameStamp>> submitted;
    ~State() { sws_freeContext(scaler); }
    void open(Dimensions size, unsigned rate, const char* name, AVPixelFormat format, bool hardware, unsigned fps);
    std::optional<Packet> encode_surface(AVFrame& surface, FrameStamp stamp);
    std::optional<Packet> encode_converted();
    AVFrame& stage_for_scaler(const AVFrame& source);
    void disable_vpp(const std::exception& error);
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
        useVideoProcessing = std::ranges::any_of(remote::streamResolutions, [&](const auto& resolution) {
            return size.width == resolution.width && size.height == resolution.height;
        });
        overlapProcessing = fps == 60;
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
        check(av_opt_set(s.codec->priv_data, "preset", "ultrafast", 0), "Cannot set the video encoder preset");
        check(av_opt_set(s.codec->priv_data, "tune", "zerolatency", 0), "Cannot set the low-latency mode");
        check(av_opt_set_int(s.codec->priv_data, "forced-idr", 1, 0), "Cannot enable H.264 recovery frames");
        check(av_opt_set(s.codec->priv_data, "x264-params", "repeat-headers=1:annexb=1", 0), "Cannot set Annex B");
    }
    check(avcodec_open2(s.codec.get(), encoder, nullptr), "Cannot open the video encoder");
    s.frame->format = format;
    s.frame->width = s.codec->width;
    s.frame->height = s.codec->height;
    check(av_frame_get_buffer(s.frame.get(), 32), "Cannot allocate the encoding frame");
    std::clog << "Video encoder " << name << " · " << size.width << 'x' << size.height << '\n';
}

Encoder::Encoder(Dimensions size, unsigned rate, unsigned fps) {
    av_log_set_level(AV_LOG_ERROR);
    auto hardware = std::make_unique<State>();
    try {
        hardware->open(size, rate, "h264_vaapi", AV_PIX_FMT_NV12, true, fps);
        state_ = std::move(hardware);
        return;
    } catch (const std::runtime_error& error) {
        std::clog << "VA-API H.264 unavailable: " << error.what() << '\n';
    }
    state_ = std::make_unique<State>();
    state_->open(size, rate, "libx264", AV_PIX_FMT_YUV420P, false, fps);
}

Encoder::~Encoder() = default;

void Encoder::request_key_frame() noexcept { state_->forceIdr = true; }

std::vector<std::uint64_t> Encoder::capture_dma_modifiers() const {
    if (!state_->useVideoProcessing) return {};
    const auto& frames = *reinterpret_cast<AVHWFramesContext*>(state_->codec->hw_frames_ctx->data);
    if (const auto native = native_rgb_modifier(frames); native && *native) return {*native, 0};
    return {0};
}

std::optional<Encoder::Packet> Encoder::State::encode_surface(AVFrame& input, FrameStamp stamp) {
    const auto pts = nextFrame++;
    input.pts = pts;
    // The software frame and VA surfaces are reused. Clear the override on
    // subsequent frames so a single recovery never forces an all-intra stream.
    input.pict_type = forceIdr ? AV_PICTURE_TYPE_I : AV_PICTURE_TYPE_NONE;
    av_packet_unref(packet.get());
    check(avcodec_send_frame(codec.get(), &input), "Cannot submit the desktop frame");
    forceIdr = false;
    submitted.emplace_back(pts, stamp);
    const auto result = avcodec_receive_packet(codec.get(), packet.get());
    if (result == AVERROR(EAGAIN)) return {};
    check(result, "Cannot encode the desktop frame");
    const auto match = std::ranges::find_if(submitted, [&](const auto& entry) { return entry.first == packet->pts; });
    if (match == submitted.end()) throw std::runtime_error("Unrecognized encoded frame timestamp");
    const auto timing = match->second;
    submitted.erase(submitted.begin(), std::next(match));
    return Packet{{reinterpret_cast<const char*>(packet->data), static_cast<std::size_t>(packet->size)},
                  timing.captured, timing.started, timing.sequence};
}

void Encoder::State::disable_vpp(const std::exception& error) {
    std::clog << "GPU color conversion unavailable: " << error.what() << '\n';
    vpp.reset();
    useVideoProcessing = false;
}

std::optional<Encoder::Packet> Encoder::State::encode_converted() {
    std::pair<AVFrame*, FrameStamp> converted;
    try {
        // Finish the older conversion before releasing its DMA-BUF, but
        // restart the reference chain with the most recent image.
        if (forceIdr && vpp->ready_pair()) vpp->receive();
        converted = vpp->receive();
    }
    catch (const std::exception& error) {
        if (vpp->pending_dma()) {
            vpp.reset();
            throw DmaCaptureUnavailable(error.what());
        }
        disable_vpp(error);
        return {};
    }
    return encode_surface(*converted.first, converted.second);
}

AVFrame& Encoder::State::stage_for_scaler(const AVFrame& source) {
    if (!rgbStaging || rgbStaging->width != source.width || rgbStaging->height != source.height ||
        rgbStaging->format != source.format) {
        rgbStaging.reset(av_frame_alloc());
        if (!rgbStaging) throw std::bad_alloc();
        rgbStaging->format = source.format;
        rgbStaging->width = source.width;
        rgbStaging->height = source.height;
        check(av_frame_get_buffer(rgbStaging.get(), 32), "Allocate padded RGB pixels for the software converter");
        check(av_frame_copy_props(rgbStaging.get(), &source), "Copy desktop color properties");
    }
    av_image_copy_plane(rgbStaging->data[0], rgbStaging->linesize[0], source.data[0],
                        source.linesize[0], source.width * 4, source.height);
    return *rgbStaging;
}

Clock::time_point Encoder::deadline() const {
    return state_->vpp ? state_->vpp->deadline() : Clock::time_point::max();
}

std::optional<Encoder::Packet> Encoder::drain_due(Clock::time_point now) {
    if (!state_->vpp || !state_->vpp->pending() || now < deadline()) return {};
    return state_->encode_converted();
}

std::optional<Encoder::Packet> Encoder::encode(const Frame& frame) {
    auto& s = *state_;
    const FrameStamp stamp{frame.captured, Clock::now(), frame.sequence};
    const auto source = raw_source(frame);
    if (s.useVideoProcessing) {
        try {
            if (s.vpp && !s.vpp->matches(source)) s.vpp.reset();
            const bool initializing = !s.vpp;
            if (initializing) s.vpp = std::make_unique<VideoProcessing>(*s.codec->hw_frames_ctx, source);
            s.vpp->submit(*s.codec->hw_frames_ctx, source, frame, stamp);
            if (initializing) std::clog << "GPU color conversion enabled (VA-API VPP, two surfaces)\n";
            if (frame.dma && !s.reportedDma) {
                std::clog << "VA-API color conversion using PipeWire DMA-BUF input (modifier 0x"
                          << std::hex << frame.dma->modifier << std::dec << ")\n";
                s.reportedDma = true;
            }
        } catch (const std::exception& error) {
            if (frame.dma) {
                s.vpp.reset();
                throw DmaCaptureUnavailable(error.what());
            }
            s.disable_vpp(error);
        }
        if (s.vpp) return (s.forceIdr || !s.overlapProcessing || s.vpp->ready_pair()) ? s.encode_converted() : std::nullopt;
    }
    if (frame.dma) throw DmaCaptureUnavailable("The video encoder cannot process PipeWire DMA-BUF input");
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
    converted->colorspace = AVCOL_SPC_BT709;
    converted->color_range = AVCOL_RANGE_MPEG;
    converted->color_primaries = AVCOL_PRI_BT709;
    converted->color_trc = AVCOL_TRC_BT709;
    const auto& scalerInput = frame.mappedPixels ? s.stage_for_scaler(source) : source;
    check(sws_scale_frame(s.scaler, converted, &scalerInput), "Cannot convert the desktop frame");
    AVFrame* input = s.frame.get();
    if (s.surface) {
        if (converted == s.mapping.get())
            av_frame_unref(s.mapping.get());
        else check(av_hwframe_transfer_data(s.surface.get(), s.frame.get(), 0), "Cannot upload the desktop frame");
        input = s.surface.get();
    }
    return s.encode_surface(*input, stamp);
}

} // namespace fw3::transfer::linux_host
