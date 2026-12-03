#include "playback.hpp"

#include <mferror.h>
#include <mftransform.h>
#include <wrl/implements.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <mutex>
#include <utility>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libswresample/swresample.h>
}

namespace fw3::media {
namespace {
using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::Make;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;

struct Codec {
    const GUID* subtype;
    AVCodecID id;
};
const Codec codecs[] = {
    {&MFAudioFormat_Dolby_AC3, AV_CODEC_ID_AC3},
    {&MFAudioFormat_Dolby_DDPlus, AV_CODEC_ID_EAC3},
    {&MFAudioFormat_DTS_RAW, AV_CODEC_ID_DTS},
    {&MFAudioFormat_DTS_HD, AV_CODEC_ID_DTS},
};

AVCodecID codec_id(IMFMediaType* type) {
    GUID major{}, subtype{};
    if (!type || FAILED(type->GetGUID(MF_MT_MAJOR_TYPE, &major)) || major != MFMediaType_Audio ||
        FAILED(type->GetGUID(MF_MT_SUBTYPE, &subtype))) return AV_CODEC_ID_NONE;
    for (const auto& codec : codecs)
        if (*codec.subtype == subtype) return codec.id;
    return AV_CODEC_ID_NONE;
}

class Decoder final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IMFTransform> {
public:
    ~Decoder() override { reset_codec(); }

    STDMETHODIMP GetStreamLimits(DWORD* inMin, DWORD* inMax, DWORD* outMin, DWORD* outMax) override {
        if (!inMin || !inMax || !outMin || !outMax) return E_POINTER;
        *inMin = *inMax = *outMin = *outMax = 1;
        return S_OK;
    }
    STDMETHODIMP GetStreamCount(DWORD* in, DWORD* out) override {
        if (!in || !out) return E_POINTER;
        *in = *out = 1;
        return S_OK;
    }
    STDMETHODIMP GetStreamIDs(DWORD, DWORD*, DWORD, DWORD*) override { return E_NOTIMPL; }
    STDMETHODIMP GetInputStreamInfo(DWORD stream, MFT_INPUT_STREAM_INFO* resultOut) override {
        if (stream) return MF_E_INVALIDSTREAMNUMBER;
        if (!resultOut) return E_POINTER;
        *resultOut = {0, MFT_INPUT_STREAM_WHOLE_SAMPLES, 0, 0, 0};
        return S_OK;
    }
    STDMETHODIMP GetOutputStreamInfo(DWORD stream, MFT_OUTPUT_STREAM_INFO* resultOut) override {
        if (stream) return MF_E_INVALIDSTREAMNUMBER;
        if (!resultOut) return E_POINTER;
        *resultOut = {MFT_OUTPUT_STREAM_WHOLE_SAMPLES | MFT_OUTPUT_STREAM_PROVIDES_SAMPLES, 0, 0};
        return S_OK;
    }
    STDMETHODIMP GetAttributes(IMFAttributes** resultOut) override {
        if (!resultOut) return E_POINTER;
        std::scoped_lock lock(mutex_);
        HRESULT hr = attributes_ ? S_OK : MFCreateAttributes(&attributes_, 1);
        if (SUCCEEDED(hr)) hr = attributes_.CopyTo(resultOut);
        return hr;
    }
    STDMETHODIMP GetInputStreamAttributes(DWORD, IMFAttributes**) override { return E_NOTIMPL; }
    STDMETHODIMP GetOutputStreamAttributes(DWORD, IMFAttributes**) override { return E_NOTIMPL; }
    STDMETHODIMP DeleteInputStream(DWORD) override { return E_NOTIMPL; }
    STDMETHODIMP AddInputStreams(DWORD, DWORD*) override { return E_NOTIMPL; }
    STDMETHODIMP GetInputAvailableType(DWORD stream, DWORD index, IMFMediaType** resultOut) override {
        if (stream) return MF_E_INVALIDSTREAMNUMBER;
        if (!resultOut) return E_POINTER;
        if (index >= std::size(codecs)) return MF_E_NO_MORE_TYPES;
        ComPtr<IMFMediaType> type;
        HRESULT hr = MFCreateMediaType(&type);
        if (SUCCEEDED(hr)) hr = type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        if (SUCCEEDED(hr)) hr = type->SetGUID(MF_MT_SUBTYPE, *codecs[index].subtype);
        if (SUCCEEDED(hr)) *resultOut = type.Detach();
        return hr;
    }
    STDMETHODIMP GetOutputAvailableType(DWORD stream, DWORD index, IMFMediaType** resultOut) override {
        if (stream) return MF_E_INVALIDSTREAMNUMBER;
        if (!resultOut) return E_POINTER;
        std::scoped_lock lock(mutex_);
        if (!input_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        if (index >= 2) return MF_E_NO_MORE_TYPES;
        return output_type(index == 0 ? MFAudioFormat_Float : MFAudioFormat_PCM, resultOut);
    }
    STDMETHODIMP SetInputType(DWORD stream, IMFMediaType* type, DWORD flags) override {
        if (stream) return MF_E_INVALIDSTREAMNUMBER;
        if (flags & ~static_cast<DWORD>(MFT_SET_TYPE_TEST_ONLY)) return E_INVALIDARG;
        const auto id = codec_id(type);
        if (type && id == AV_CODEC_ID_NONE) return MF_E_INVALIDMEDIATYPE;
        if (flags == MFT_SET_TYPE_TEST_ONLY) return S_OK;
        std::scoped_lock lock(mutex_);
        reset_codec();
        input_ = type;
        output_.Reset();
        rate_ = 48000;
        channels_ = 2;
        if (type) {
            type->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate_);
            type->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels_);
            if (rate_ < 8000 || rate_ > 192000) rate_ = 48000;
            if (!channels_ || channels_ > 8) channels_ = 2;
        }
        return S_OK;
    }
    STDMETHODIMP SetOutputType(DWORD stream, IMFMediaType* type, DWORD flags) override {
        if (stream) return MF_E_INVALIDSTREAMNUMBER;
        if (flags & ~static_cast<DWORD>(MFT_SET_TYPE_TEST_ONLY)) return E_INVALIDARG;
        std::scoped_lock lock(mutex_);
        GUID subtype{}, major{};
        UINT32 rate{}, count{}, bits{};
        if (type) {
            if (!input_) return MF_E_TRANSFORM_TYPE_NOT_SET;
            if (FAILED(type->GetGUID(MF_MT_MAJOR_TYPE, &major)) || major != MFMediaType_Audio ||
                FAILED(type->GetGUID(MF_MT_SUBTYPE, &subtype)) ||
                (subtype != MFAudioFormat_Float && subtype != MFAudioFormat_PCM) ||
                FAILED(type->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate)) || rate != rate_ ||
                FAILED(type->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &count)) || count != channels_ ||
                FAILED(type->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &bits)) ||
                bits != (subtype == MFAudioFormat_Float ? 32u : 16u)) return MF_E_INVALIDMEDIATYPE;
        }
        if (!flags) {
            if (pending_) return MF_E_TRANSFORM_CANNOT_CHANGE_MEDIATYPE_WHILE_PROCESSING;
            output_ = type;
            format_ = subtype == MFAudioFormat_Float ? AV_SAMPLE_FMT_FLT : AV_SAMPLE_FMT_S16;
            swr_free(&resample_);
        }
        return S_OK;
    }
    STDMETHODIMP GetInputCurrentType(DWORD stream, IMFMediaType** resultOut) override {
        if (stream) return MF_E_INVALIDSTREAMNUMBER;
        if (!resultOut) return E_POINTER;
        std::scoped_lock lock(mutex_);
        return input_ ? input_.CopyTo(resultOut) : MF_E_TRANSFORM_TYPE_NOT_SET;
    }
    STDMETHODIMP GetOutputCurrentType(DWORD stream, IMFMediaType** resultOut) override {
        if (stream) return MF_E_INVALIDSTREAMNUMBER;
        if (!resultOut) return E_POINTER;
        std::scoped_lock lock(mutex_);
        return output_ ? output_.CopyTo(resultOut) : MF_E_TRANSFORM_TYPE_NOT_SET;
    }
    STDMETHODIMP GetInputStatus(DWORD stream, DWORD* flags) override {
        if (stream) return MF_E_INVALIDSTREAMNUMBER;
        if (!flags) return E_POINTER;
        std::scoped_lock lock(mutex_);
        *flags = input_ && output_ && !pending_ && !draining_ ? MFT_INPUT_STATUS_ACCEPT_DATA : 0;
        return S_OK;
    }
    STDMETHODIMP GetOutputStatus(DWORD* flags) override {
        if (!flags) return E_POINTER;
        std::scoped_lock lock(mutex_);
        *flags = pending_ ? MFT_OUTPUT_STATUS_SAMPLE_READY : 0;
        return S_OK;
    }
    STDMETHODIMP SetOutputBounds(LONGLONG, LONGLONG) override { return E_NOTIMPL; }
    STDMETHODIMP ProcessEvent(DWORD, IMFMediaEvent*) override { return E_NOTIMPL; }
    STDMETHODIMP ProcessMessage(MFT_MESSAGE_TYPE message, ULONG_PTR) override {
        std::scoped_lock lock(mutex_);
        switch (message) {
        case MFT_MESSAGE_COMMAND_FLUSH:
        case MFT_MESSAGE_NOTIFY_START_OF_STREAM:
            if (decoder_) avcodec_flush_buffers(decoder_);
            swr_free(&resample_);
            pending_ = draining_ = false;
            timestamp_ = 0;
            discontinuity_ = true;
            break;
        case MFT_MESSAGE_COMMAND_DRAIN:
            if (decoder_) {
                draining_ = true;
                if (!pending_) pending_ = avcodec_send_packet(decoder_, nullptr) >= 0;
            }
            break;
        case MFT_MESSAGE_NOTIFY_END_STREAMING:
            reset_codec();
            break;
        }
        return S_OK;
    }
    STDMETHODIMP ProcessInput(DWORD stream, IMFSample* sample, DWORD flags) override {
        if (stream) return MF_E_INVALIDSTREAMNUMBER;
        if (!sample) return E_POINTER;
        if (flags) return E_INVALIDARG;
        std::scoped_lock lock(mutex_);
        if (!input_ || !output_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        if (pending_ || draining_) return MF_E_NOTACCEPTING;
        const HRESULT ready = ensure_codec();
        if (FAILED(ready)) return ready;
        ComPtr<IMFMediaBuffer> bytes;
        HRESULT hr = sample->ConvertToContiguousBuffer(&bytes);
        if (FAILED(hr)) return hr;
        BYTE* data{};
        DWORD length{};
        hr = bytes->Lock(&data, nullptr, &length);
        if (FAILED(hr)) return hr;
        int result = -1;
        if (length && length <= 2 * 1024 * 1024) {
            result = av_new_packet(packet_, static_cast<int>(length));
            if (result >= 0) std::memcpy(packet_->data, data, length);
        }
        bytes->Unlock();
        if (result < 0) return MF_E_INVALID_STREAM_DATA;
        UINT32 discontinuous{};
        if (SUCCEEDED(sample->GetUINT32(MFSampleExtension_Discontinuity, &discontinuous)) && discontinuous) {
            avcodec_flush_buffers(decoder_);
            swr_free(&resample_);
            discontinuity_ = true;
        }
        LONGLONG time{};
        if (SUCCEEDED(sample->GetSampleTime(&time))) timestamp_ = time;
        result = avcodec_send_packet(decoder_, packet_);
        av_packet_unref(packet_);
        if (result < 0) return MF_E_INVALID_STREAM_DATA;
        pending_ = true;
        return S_OK;
    }
    STDMETHODIMP ProcessOutput(DWORD flags, DWORD count, MFT_OUTPUT_DATA_BUFFER* buffers, DWORD* status) override {
        if (!buffers || !status) return E_POINTER;
        if (flags || count != 1 || buffers[0].pSample) return E_INVALIDARG;
        std::scoped_lock lock(mutex_);
        if (!input_ || !output_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        *status = 0;
        buffers[0].dwStatus = 0;
        buffers[0].pEvents = nullptr;
        if (!pending_) return MF_E_TRANSFORM_NEED_MORE_INPUT;
        int result = avcodec_receive_frame(decoder_, frame_);
        if (result == AVERROR(EAGAIN) && draining_) {
            if (avcodec_send_packet(decoder_, nullptr) >= 0) result = avcodec_receive_frame(decoder_, frame_);
        }
        if (result < 0) {
            pending_ = false;
            return result == AVERROR(EAGAIN) || result == AVERROR_EOF
                ? MF_E_TRANSFORM_NEED_MORE_INPUT : MF_E_INVALID_STREAM_DATA;
        }
        const HRESULT hr = make_sample(&buffers[0].pSample);
        av_frame_unref(frame_);
        return hr;
    }

private:
    HRESULT output_type(REFGUID subtype, IMFMediaType** resultOut) const {
        WAVEFORMATEXTENSIBLE wave{};
        AVChannelLayout layout{};
        av_channel_layout_default(&layout, static_cast<int>(channels_));
        const auto bits = static_cast<WORD>(subtype == MFAudioFormat_Float ? 32 : 16);
        wave.Format = {WAVE_FORMAT_EXTENSIBLE, static_cast<WORD>(channels_), rate_,
                       rate_ * channels_ * bits / 8, static_cast<WORD>(channels_ * bits / 8),
                       bits, static_cast<WORD>(sizeof(wave) - sizeof(wave.Format))};
        wave.Samples.wValidBitsPerSample = bits;
        if (layout.order == AV_CHANNEL_ORDER_NATIVE) wave.dwChannelMask = static_cast<DWORD>(layout.u.mask);
        wave.SubFormat = subtype;
        av_channel_layout_uninit(&layout);
        ComPtr<IMFMediaType> type;
        HRESULT hr = MFCreateMediaType(&type);
        if (SUCCEEDED(hr)) hr = MFInitMediaTypeFromWaveFormatEx(type.Get(), &wave.Format, sizeof(wave));
        if (SUCCEEDED(hr)) *resultOut = type.Detach();
        return hr;
    }

    HRESULT ensure_codec() {
        if (decoder_) return S_OK;
        const AVCodec* codec = avcodec_find_decoder(codec_id(input_.Get()));
        if (!codec) return MF_E_TOPO_CODEC_NOT_FOUND;
        decoder_ = avcodec_alloc_context3(codec);
        frame_ = av_frame_alloc();
        packet_ = av_packet_alloc();
        if (!decoder_ || !frame_ || !packet_) {
            reset_codec();
            return E_OUTOFMEMORY;
        }
        decoder_->sample_rate = static_cast<int>(rate_);
        if (avcodec_open2(decoder_, codec, nullptr) < 0) {
            reset_codec();
            return MF_E_INVALIDMEDIATYPE;
        }
        return S_OK;
    }

    HRESULT make_sample(IMFSample** resultOut) {
        if (!frame_->ch_layout.nb_channels || frame_->sample_rate <= 0 || frame_->nb_samples <= 0)
            return MF_E_INVALID_STREAM_DATA;
        const auto sourceFormat = static_cast<AVSampleFormat>(frame_->format);
        if (!resample_ || sourceFormat_ != sourceFormat || sourceRate_ != frame_->sample_rate ||
            av_channel_layout_compare(&sourceLayout_, &frame_->ch_layout) != 0) {
            swr_free(&resample_);
            av_channel_layout_uninit(&sourceLayout_);
            AVChannelLayout outputLayout{};
            av_channel_layout_default(&outputLayout, static_cast<int>(channels_));
            int result = swr_alloc_set_opts2(&resample_, &outputLayout, format_, static_cast<int>(rate_),
                &frame_->ch_layout, sourceFormat, frame_->sample_rate, 0, nullptr);
            av_channel_layout_uninit(&outputLayout);
            if (result >= 0) result = swr_init(resample_);
            if (result >= 0) result = av_channel_layout_copy(&sourceLayout_, &frame_->ch_layout);
            if (result < 0) {
                swr_free(&resample_);
                return MF_E_INVALID_STREAM_DATA;
            }
            sourceFormat_ = sourceFormat;
            sourceRate_ = frame_->sample_rate;
        }
        const int frames = swr_get_out_samples(resample_, frame_->nb_samples);
        const int block = av_get_bytes_per_sample(format_) * static_cast<int>(channels_);
        if (frames <= 0 || frames > 65536) return MF_E_INVALID_STREAM_DATA;
        ComPtr<IMFMediaBuffer> bytes;
        HRESULT hr = MFCreateMemoryBuffer(static_cast<DWORD>(frames * block), &bytes);
        if (FAILED(hr)) return hr;
        BYTE* data{};
        hr = bytes->Lock(&data, nullptr, nullptr);
        if (FAILED(hr)) return hr;
        const int written = swr_convert(resample_, &data, frames,
            const_cast<const BYTE**>(frame_->extended_data), frame_->nb_samples);
        bytes->Unlock();
        if (written <= 0) return MF_E_INVALID_STREAM_DATA;
        hr = bytes->SetCurrentLength(static_cast<DWORD>(written * block));
        ComPtr<IMFSample> sample;
        if (SUCCEEDED(hr)) hr = MFCreateSample(&sample);
        if (SUCCEEDED(hr)) hr = sample->AddBuffer(bytes.Get());
        const LONGLONG duration = static_cast<LONGLONG>(written) * 10000000 / rate_;
        if (SUCCEEDED(hr)) hr = sample->SetSampleTime(timestamp_);
        if (SUCCEEDED(hr)) hr = sample->SetSampleDuration(duration);
        if (SUCCEEDED(hr) && discontinuity_) hr = sample->SetUINT32(MFSampleExtension_Discontinuity, TRUE);
        if (SUCCEEDED(hr)) {
            *resultOut = sample.Detach();
            timestamp_ += duration;
            discontinuity_ = false;
        }
        return hr;
    }

    void reset_codec() {
        swr_free(&resample_);
        av_channel_layout_uninit(&sourceLayout_);
        av_packet_free(&packet_);
        av_frame_free(&frame_);
        avcodec_free_context(&decoder_);
        pending_ = draining_ = false;
        timestamp_ = 0;
        discontinuity_ = true;
    }

    std::mutex mutex_;
    ComPtr<IMFAttributes> attributes_;
    ComPtr<IMFMediaType> input_, output_;
    AVCodecContext* decoder_{};
    AVFrame* frame_{};
    AVPacket* packet_{};
    SwrContext* resample_{};
    AVChannelLayout sourceLayout_{};
    AVSampleFormat format_ = AV_SAMPLE_FMT_FLT, sourceFormat_ = AV_SAMPLE_FMT_NONE;
    int sourceRate_{};
    UINT32 rate_ = 48000, channels_ = 2;
    LONGLONG timestamp_{};
    bool pending_{}, draining_{}, discontinuity_ = true;
};

class Factory final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IClassFactory> {
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID iid, void** resultOut) override {
        if (!resultOut) return E_POINTER;
        *resultOut = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        const auto decoder = Make<Decoder>();
        return decoder ? decoder.CopyTo(iid, resultOut) : E_OUTOFMEMORY;
    }
    STDMETHODIMP LockServer(BOOL) override { return S_OK; }
};
}

HRESULT register_surround_decoder(IClassFactory** registration) {
    const auto factory = Make<Factory>();
    if (!factory) return E_OUTOFMEMORY;
    std::array<MFT_REGISTER_TYPE_INFO, std::size(codecs)> inputs{};
    for (size_t i = 0; i < inputs.size(); ++i) inputs[i] = {MFMediaType_Audio, *codecs[i].subtype};
    const MFT_REGISTER_TYPE_INFO outputs[] = {
        {MFMediaType_Audio, MFAudioFormat_Float}, {MFMediaType_Audio, MFAudioFormat_PCM}
    };
    const HRESULT result = MFTRegisterLocal(factory.Get(), MFT_CATEGORY_AUDIO_DECODER,
        L"FW3 Surround Audio Decoder", MFT_ENUM_FLAG_SYNCMFT,
        static_cast<UINT32>(inputs.size()), inputs.data(), static_cast<UINT32>(std::size(outputs)), outputs);
    if (SUCCEEDED(result)) return factory.CopyTo(registration);
    return result;
}
}


