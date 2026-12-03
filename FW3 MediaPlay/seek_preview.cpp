#include "seek_preview.hpp"
#include "playback.hpp"

#include <algorithm>
#include <d3d10.h>
#include <mfreadwrite.h>
#include <utility>

namespace fw3::media {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr auto videoStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);

class WarmupPriority {
public:
    explicit WarmupPriority(bool warmup) noexcept
        : lowered_(warmup && SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN)) {}
    ~WarmupPriority() { restore(); }
    void restore() noexcept {
        if (std::exchange(lowered_, false)) SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
    }
private:
    bool lowered_;
};

bool visible_frame_size(IMFMediaType& type, UINT& width, UINT& height) {
    if (FAILED(MFGetAttributeSize(&type, MF_MT_FRAME_SIZE, &width, &height)) || !width || !height) return false;
    // Hardware decoders can pad the texture while reporting the original display area.
    for (const auto& attribute : {MF_MT_MINIMUM_DISPLAY_APERTURE, MF_MT_GEOMETRIC_APERTURE}) {
        MFVideoArea area{};
        UINT bytes{};
        if (FAILED(type.GetBlob(attribute, reinterpret_cast<UINT8*>(&area), sizeof(area), &bytes))) continue;
        if (bytes != sizeof(area) || area.OffsetX.value || area.OffsetX.fract ||
            area.OffsetY.value || area.OffsetY.fract || area.Area.cx <= 0 || area.Area.cy <= 0 ||
            static_cast<UINT>(area.Area.cx) > width || static_cast<UINT>(area.Area.cy) > height) return false;
        width = static_cast<UINT>(area.Area.cx);
        height = static_cast<UINT>(area.Area.cy);
        break;
    }
    return true;
}

class Decoder {
public:
    bool open(const std::wstring& path) {
        clear_file();
        wchar_t absolute[MAX_PATH]{};
        const DWORD length = GetFullPathNameW(path.c_str(), MAX_PATH, absolute, nullptr);
        if (!length || length >= MAX_PATH || absolute[1] != L':') return false;
        const wchar_t root[]{absolute[0], L':', L'\\', L'\0'};
        if (GetDriveTypeW(root) != DRIVE_FIXED) return false;
        if (!device_ && !start()) return false;
        HRESULT hr = MFCreateSourceReaderFromURL(absolute, attributes_.Get(), &reader_);
        if (SUCCEEDED(hr)) hr = reader_->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
        if (SUCCEEDED(hr)) hr = reader_->SetStreamSelection(videoStream, TRUE);
        ComPtr<IMFMediaType> native;
        if (SUCCEEDED(hr)) hr = reader_->GetNativeMediaType(videoStream, 0, &native);
        if (FAILED(hr)) return false;
        const auto interlace = MFGetAttributeUINT32(native.Get(), MF_MT_INTERLACE_MODE, 0);
        if (interlace && interlace != MFVideoInterlace_Progressive &&
            interlace != MFVideoInterlace_MixedInterlaceOrProgressive) return false;

        const auto transfer = MFGetAttributeUINT32(native.Get(), MF_MT_TRANSFER_FUNCTION, 0);
        const auto matrix = MFGetAttributeUINT32(native.Get(), MF_MT_YUV_MATRIX, 0);
        const auto range = MFGetAttributeUINT32(native.Get(), MF_MT_VIDEO_NOMINAL_RANGE, 0);
        if ((transfer && transfer != MFVideoTransFunc_709 && transfer != MFVideoTransFunc_22) ||
            (matrix && matrix != MFVideoTransferMatrix_BT709 && matrix != MFVideoTransferMatrix_BT601) ||
            (range && range != MFNominalRange_16_235 && range != MFNominalRange_0_255))
            return false;
        ComPtr<IMFMediaType> output;
        hr = MFCreateMediaType(&output);
        if (SUCCEEDED(hr)) hr = output->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        if (SUCCEEDED(hr)) hr = output->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        if (SUCCEEDED(hr)) hr = reader_->SetCurrentMediaType(videoStream, nullptr, output.Get());
        if (SUCCEEDED(hr)) hr = reader_->GetCurrentMediaType(videoStream, output.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !visible_frame_size(*output.Get(), width_, height_)) return false;
        const auto outputMatrix = MFGetAttributeUINT32(output.Get(), MF_MT_YUV_MATRIX, matrix);
        const auto outputRange = MFGetAttributeUINT32(output.Get(), MF_MT_VIDEO_NOMINAL_RANGE, range);
        if ((outputMatrix && outputMatrix != MFVideoTransferMatrix_BT709 && outputMatrix != MFVideoTransferMatrix_BT601) ||
            (outputRange && outputRange != MFNominalRange_16_235 && outputRange != MFNominalRange_0_255)) return false;
        const bool rec601 = outputMatrix == MFVideoTransferMatrix_BT601 || (!outputMatrix && height_ <= 576);
        const bool full = outputRange == MFNominalRange_0_255;
        const auto colorSpace = rec601
            ? (full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P601 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601)
            : (full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709);
        return SUCCEEDED(surface_.open(*device_.Get(), width_, height_, colorSpace));
    }

    void clear_file() noexcept {
        reader_.Reset();
        surface_ = {};
    }

    template<class Continue>
    bool show(double seconds, bool moving, LONGLONG* submittedAt, const Continue& keepGoing) {
        PROPVARIANT position{};
        position.vt = VT_I8;
        position.hVal.QuadPart = static_cast<LONGLONG>(seconds * 10000000.0);
        if (FAILED(reader_->SetCurrentPosition(GUID_NULL, position))) return false;
        ComPtr<IMFSample> sample;
        return read(sample, previewAt_) && keepGoing() && prepare(*sample.Get()) &&
               SUCCEEDED(surface_.submit(moving ? 0 : 1, submittedAt));
    }

    template<class Wait, class Presented>
    void play(double rate, Clock::time_point started, const Wait& wait, const Presented& onPresented) {
        auto last = previewAt_;
        while (wait(Clock::now())) {
            ComPtr<IMFSample> sample;
            LONGLONG timestamp{};
            if (!read(sample, timestamp)) return;
            if (timestamp <= last) continue;
            const auto due = started + std::chrono::duration_cast<Clock::duration>(
                std::chrono::duration<double>((timestamp - previewAt_) / (10000000.0 * rate)));
            if (!prepare(*sample.Get()) || !wait(due)) return;
            LONGLONG submitted{};
            if (FAILED(surface_.submit(0, &submitted))) return;
            onPresented(timestamp / 10000000.0, submitted);
            last = timestamp;
        }
    }

    double preview_time() const noexcept { return previewAt_ / 10000000.0; }
    IDXGISwapChain1* output() const { return surface_.swap_chain(); }

private:
    bool read(ComPtr<IMFSample>& sample, LONGLONG& timestamp) {
        for (int attempt = 0; attempt < 8; ++attempt) {
            DWORD flags{};
            if (FAILED(reader_->ReadSample(videoStream, 0, nullptr, &flags, &timestamp, &sample)) ||
                (flags & MF_SOURCE_READERF_ENDOFSTREAM)) return false;
            if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
                ComPtr<IMFMediaType> type;
                UINT width{}, height{};
                GUID subtype{};
                if (FAILED(reader_->GetCurrentMediaType(videoStream, &type)) ||
                    !visible_frame_size(*type.Get(), width, height) ||
                    FAILED(type->GetGUID(MF_MT_SUBTYPE, &subtype)) || subtype != MFVideoFormat_NV12 ||
                    width != width_ || height != height_) return false;
            }
            if (sample) {
                if (MFGetAttributeUINT32(sample.Get(), MFSampleExtension_Interlaced, FALSE)) return false;
                return true;
            }
        }
        return false;
    }

    bool prepare(IMFSample& sample) {
        ComPtr<IMFMediaBuffer> buffer;
        ComPtr<IMFDXGIBuffer> gpu;
        ComPtr<ID3D11Texture2D> texture;
        UINT slice{};
        return SUCCEEDED(sample.GetBufferByIndex(0, &buffer)) && SUCCEEDED(buffer.As(&gpu)) &&
               SUCCEEDED(gpu->GetResource(IID_PPV_ARGS(&texture))) && SUCCEEDED(gpu->GetSubresourceIndex(&slice)) &&
               SUCCEEDED(surface_.prepare(*texture.Get(), slice));
    }

    bool start() {
        if (FAILED(platform_.start())) return false;
        ComPtr<ID3D11Device> device;
        HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                      D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr, 0,
                                      D3D11_SDK_VERSION, &device, nullptr, nullptr);
        ComPtr<ID3D10Multithread> multithread;
        if (SUCCEEDED(hr) && SUCCEEDED(device.As(&multithread))) multithread->SetMultithreadProtected(TRUE);
        UINT token{};
        ComPtr<IMFDXGIDeviceManager> manager;
        if (SUCCEEDED(hr)) hr = MFCreateDXGIDeviceManager(&token, &manager);
        if (SUCCEEDED(hr)) hr = manager->ResetDevice(device.Get(), token);
        if (SUCCEEDED(hr)) hr = MFCreateAttributes(&attributes_, 3);
        if (SUCCEEDED(hr)) hr = attributes_->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, manager.Get());
        if (SUCCEEDED(hr)) hr = attributes_->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
        if (SUCCEEDED(hr)) hr = attributes_->SetUINT32(MF_LOW_LATENCY, TRUE);
        if (FAILED(hr)) return false;
        device_ = std::move(device);
        return true;
    }

    Platform platform_;
    ComPtr<ID3D11Device> device_;
    ComPtr<IMFAttributes> attributes_;
    ComPtr<IMFSourceReader> reader_;
    PreviewSurface surface_;
    LONGLONG previewAt_{};
    UINT width_{}, height_{};
};

}

bool SeekPreview::request(HWND owner, WPARAM generation, double seconds, double rate, bool warmup) {
    try {
        std::scoped_lock lock(mutex_);
        if (path_.empty()) return false;
        if (!thread_.joinable()) {
            wakeSignal_.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
            thread_ = std::jthread([this](std::stop_token stop) { run(stop); });
        }
        if (generation_ != generation) {
            ready_.reset();
            release_.reset();
            playingRequest_.reset();
            resumePresentedAt_ = 0;
        }
        generation_ = generation;
        pending_ = Request{owner, generation, seconds, rate, warmup};
        notify();
        return true;
    } catch (...) {
        return false;
    }
}

std::optional<double> SeekPreview::resume(WPARAM generation, double seconds, bool waitForNativeFrame) {
    std::scoped_lock lock(mutex_);
    if (generation_ != generation || pending_ || playingRequest_ != seconds) return {};
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    const auto duration = waitForNativeFrame ? std::chrono::milliseconds(seek_preview_handoff_ms) : 75ms;
    release_ = Release{Clock::now() + duration, now.QuadPart};
    notify();
    return playingTime_;
}

LONGLONG SeekPreview::resume_present_time() {
    std::scoped_lock lock(mutex_);
    return resumePresentedAt_;
}

void SeekPreview::set_file(const wchar_t* path) {
    std::scoped_lock lock(mutex_);
    path_ = path ? path : L"";
    generation_ = 0;
    pending_.reset();
    ready_.reset();
    release_.reset();
    playingRequest_.reset();
    resumePresentedAt_ = 0;
    if (thread_.joinable()) {
        fileChanged_ = true;
        notify();
    }
}

void SeekPreview::cancel() {
    std::scoped_lock lock(mutex_);
    generation_ = 0;
    pending_.reset();
    ready_.reset();
    release_.reset();
    playingRequest_.reset();
    notify();
}

std::optional<SeekPreview::Result> SeekPreview::take(WPARAM generation) {
    std::scoped_lock lock(mutex_);
    if (generation != generation_) return {};
    return std::exchange(ready_, {});
}

void SeekPreview::notify() noexcept {
    wakeup_.notify_one();
    if (wakeSignal_) SetEvent(wakeSignal_.get());
}

void SeekPreview::run(std::stop_token stop) {
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return;
    {
        const Signal pacing(wakeSignal_ ? CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                                                TIMER_MODIFY_STATE | SYNCHRONIZE) : nullptr);
        const std::stop_callback wakeOnStop(stop, [this] {
            if (wakeSignal_) SetEvent(wakeSignal_.get());
        });
        Decoder decoder;
        std::wstring path;
        bool needsSource = true;
        bool supported = false;
        while (!stop.stop_requested()) {
            std::optional<Request> job;
            bool clear{}, open{};
            {
                std::unique_lock lock(mutex_);
                if (!wakeup_.wait(lock, stop, [this] { return fileChanged_ || pending_; })) break;
                clear = std::exchange(fileChanged_, false);
                job = std::exchange(pending_, {});
                if (clear) needsSource = true;
                if (job && needsSource) {
                    path = path_;
                    needsSource = false;
                    open = true;
                }
            }
            WarmupPriority priority(job && job->warmup);
            if (open) supported = decoder.open(path);
            else if (clear) decoder.clear_file();
            if (!job) continue;
            auto& request = *job;
            {
                std::scoped_lock lock(mutex_);
                if (generation_ != request.generation) continue;
                if (pending_ && pending_->generation == request.generation) {
                    request = std::move(*pending_);
                    pending_.reset();
                }
            }
            if (!request.warmup) priority.restore();
            const bool moving = request.rate > 0;
            LONGLONG submittedAt{};
            const bool presented = supported && decoder.show(request.seconds, moving, &submittedAt, [&] {
                std::scoped_lock lock(mutex_);
                return !stop.stop_requested() && generation_ == request.generation;
            });
            priority.restore();
            const auto started = Clock::now();
            {
                std::scoped_lock lock(mutex_);
                if (generation_ != request.generation || (!presented && pending_)) continue;
                if (presented && moving) {
                    playingRequest_ = request.seconds;
                    playingTime_ = decoder.preview_time();
                }
                const bool notify = !ready_;
                ready_ = Result{presented ? decoder.output() : nullptr, request.seconds, submittedAt, request.warmup};
                if (notify && !PostMessageW(request.owner, seek_preview_ready, request.generation, 0)) ready_.reset();
            }
            if (!presented || !moving) continue;

            // Each seek leaves a running presentation clock. A new request interrupts the
            // wait for a future frame. Release only puts a deadline on the same clock.
            decoder.play(request.rate, started, [&](Clock::time_point due) {
                std::unique_lock lock(mutex_);
                const auto interrupted = [&] {
                    return stop.stop_requested() || generation_ != request.generation || pending_;
                };
                while (!interrupted()) {
                    const auto now = Clock::now();
                    if (release_ && now >= release_->deadline) return false;
                    if (now >= due) return true;
                    const bool released = release_.has_value();
                    const auto wake = released ? (std::min)(due, release_->deadline) : due;
                    if (pacing) {
                        using Tick = std::chrono::duration<LONGLONG, std::ratio<1, 10000000>>;
                        LARGE_INTEGER when{};
                        when.QuadPart = -(std::max)(1LL, std::chrono::ceil<Tick>(wake - Clock::now()).count());
                        if (SetWaitableTimer(pacing.get(), &when, 0, nullptr, nullptr, FALSE)) {
                            const HANDLE signals[]{wakeSignal_.get(), pacing.get()};
                            lock.unlock();
                            const auto event = WaitForMultipleObjects(2, signals, FALSE, INFINITE);
                            lock.lock();
                            if (event != WAIT_FAILED) continue;
                        }
                    }
                    wakeup_.wait_until(lock, stop, wake, [&] {
                        return interrupted() || release_.has_value() != released;
                    });
                }
                return false;
            }, [&](double seconds, LONGLONG submitted) {
                std::scoped_lock lock(mutex_);
                if (generation_ != request.generation) return;
                playingTime_ = seconds;
                if (release_ && !resumePresentedAt_ && submitted >= release_->timestamp)
                    resumePresentedAt_ = submitted;
            });

            std::scoped_lock lock(mutex_);
            if (generation_ != request.generation) continue;
            playingRequest_.reset();
            if (std::exchange(release_, {}))
                PostMessageW(request.owner, seek_preview_finished, request.generation, 0);
        }
    }
    CoUninitialize();
}

}
