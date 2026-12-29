#include "remote_audio.hpp"

#include "transfer.hpp"
#include "wait_stop.hpp"

#include <windows.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <wrl/implements.h>

#include <algorithm>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <vector>

namespace fw3::transfer::remote {
namespace {

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::FtmBase;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;
using Microsoft::WRL::ClassicCom;

struct AudioError : std::runtime_error {
    explicit AudioError(HRESULT hr) : std::runtime_error("Cannot use Windows audio"), code(hr) {}
    HRESULT code;
};

void check(HRESULT hr) {
    if (FAILED(hr)) throw AudioError(hr);
}

struct Apartment {
    Apartment() {
        const auto result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (result == RPC_E_CHANGED_MODE) return;
        check(result);
        ownsInitialization = true;
    }
    ~Apartment() { if (ownsInitialization) CoUninitialize(); }
    bool ownsInitialization{};
};

struct Handle {
    HANDLE value{};
    ~Handle() { if (value) CloseHandle(value); }
};

class AudioStream {
public:
    explicit AudioStream(IAudioClient& client) : client_(client) { check(client_.Start()); }
    ~AudioStream() { client_.Stop(); }
    AudioStream(const AudioStream&) = delete;
    AudioStream& operator=(const AudioStream&) = delete;

private:
    IAudioClient& client_;
};

class OutputLock {
public:
    OutputLock() {
        handle_.value = CreateMutexW(nullptr, FALSE, L"Local\\FW3TransferRemoteAudio");
        if (!handle_.value) return;
        const auto acquired = WaitForSingleObject(handle_.value, 0);
        owned = acquired == WAIT_OBJECT_0 || acquired == WAIT_ABANDONED;
    }
    ~OutputLock() { if (owned) ReleaseMutex(handle_.value); }
    bool owned{};

private:
    Handle handle_;
};

ComPtr<IMMDeviceEnumerator> make_enumerator() {
    ComPtr<IMMDeviceEnumerator> result;
    check(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&result)));
    return result;
}

ComPtr<IAudioEndpointVolume> output_volume(IMMDevice& device) {
    ComPtr<IAudioEndpointVolume> volume;
    check(device.Activate(__uuidof(IAudioEndpointVolume), CLSCTX_INPROC_SERVER, nullptr,
                          reinterpret_cast<void**>(volume.GetAddressOf())));
    return volume;
}

std::filesystem::path recovery_path(const std::filesystem::path& folder) {
    return folder / L"remote-audio-restore.txt";
}

void save_audio_recovery(const std::filesystem::path& ledger, const std::vector<std::string>& pending) {
    if (pending.empty()) {
        std::filesystem::remove(ledger);
        return;
    }
    std::string record;
    for (const auto& id : pending) {
        record += id;
        record += '\n';
    }
    write_durable_setting(ledger, record);
}

struct AudioRecovery {
    std::vector<std::string> pending;
    bool failed{};
};

AudioRecovery restore_outputs(IMMDeviceEnumerator& devices, const std::filesystem::path& ledger) {
    if (!std::filesystem::exists(ledger)) return {};
    if (std::filesystem::file_size(ledger) > 256 * 1024)
        throw std::runtime_error("Invalid audio recovery record size");
    std::ifstream file(ledger);
    if (!file) throw std::runtime_error("Cannot read the audio recovery record");
    AudioRecovery recovery;
    std::size_t entries{};
    for (std::string id; std::getline(file, id);) {
        if (id.empty()) continue;
        ++entries;
        try {
            ComPtr<IMMDevice> device;
            const auto endpoint = wide(id);
            const auto found = devices.GetDevice(endpoint.c_str(), &device);
            if (found == HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) {
                recovery.pending.push_back(std::move(id));
                continue;
            }
            check(found);
            DWORD state{};
            check(device->GetState(&state));
            if (state != DEVICE_STATE_ACTIVE) {
                recovery.pending.push_back(std::move(id));
                continue;
            }
            check(output_volume(*device.Get())->SetMute(FALSE, nullptr));
        } catch (...) {
            recovery.pending.push_back(std::move(id));
            recovery.failed = true;
        }
    }
    if (!file.eof()) throw std::runtime_error("Cannot read the audio recovery record");
    file.close();
    if (!entries || recovery.pending.size() != entries) save_audio_recovery(ledger, recovery.pending);
    return recovery;
}

enum class OutputWatch { mute, playback };

class OutputNotifications final : public RuntimeClass<RuntimeClassFlags<ClassicCom>,
                                                     IMMNotificationClient, IAudioEndpointVolumeCallback, FtmBase> {
public:
    explicit OutputNotifications(OutputWatch mode) : mode_(mode) {}

    Handle changed{CreateEventW(nullptr, FALSE, FALSE, nullptr)};

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return topology_changed(); }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return topology_changed(); }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return topology_changed(); }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        return flow == eRender && (mode_ == OutputWatch::mute || role == eConsole) ? signal() : S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA notification) override {
        return notification && !notification->bMuted ? signal() : S_OK;
    }

private:
    HRESULT topology_changed() const noexcept { return mode_ == OutputWatch::mute ? signal() : S_OK; }
    HRESULT signal() const noexcept { return SetEvent(changed.value) ? S_OK : HRESULT_FROM_WIN32(GetLastError()); }
    OutputWatch mode_;
};

class EndpointWatch {
public:
    EndpointWatch(IMMDeviceEnumerator& devices, OutputWatch mode)
        : devices_(devices), notifications_(Microsoft::WRL::Make<OutputNotifications>(mode)) {
        if (!notifications_ || !notifications_->changed.value)
            throw std::runtime_error("Cannot watch Windows audio outputs");
        check(devices_.RegisterEndpointNotificationCallback(notifications_.Get()));
    }

    ~EndpointWatch() { devices_.UnregisterEndpointNotificationCallback(notifications_.Get()); }
    EndpointWatch(const EndpointWatch&) = delete;
    EndpointWatch& operator=(const EndpointWatch&) = delete;

    HANDLE changed() const { return notifications_->changed.value; }
    IAudioEndpointVolumeCallback& volume_notifications() const { return *notifications_.Get(); }

private:
    IMMDeviceEnumerator& devices_;
    ComPtr<OutputNotifications> notifications_;
};

class MuteOutputs {
public:
    explicit MuteOutputs(const std::filesystem::path& folder)
        : ledger_(recovery_path(folder)), devices_(make_enumerator()) {
        if (!lock_.owned) throw std::runtime_error("Another session owns the audio outputs");
        auto recovery = restore_outputs(*devices_.Get(), ledger_);
        if (recovery.failed) throw std::runtime_error("Cannot restore the previous audio output state");
        restore_ = std::move(recovery.pending);
        notifications_.emplace(*devices_.Get(), OutputWatch::mute);
    }

    ~MuteOutputs() {
        volumes_.clear();
        notifications_.reset();
        try { restore_outputs(*devices_.Get(), ledger_); } catch (...) {}
    }

    HANDLE changed() const { return notifications_->changed(); }

    void silence_active_outputs() {
        ComPtr<IMMDeviceCollection> active;
        check(devices_->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &active));
        UINT count{};
        check(active->GetCount(&count));
        ++scan_;
        for (UINT index = 0; index < count; ++index) {
            ComPtr<IMMDevice> device;
            check(active->Item(index, &device));
            LPWSTR raw{};
            check(device->GetId(&raw));
            const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> id(raw, CoTaskMemFree);
            auto& endpoint = volumes_[raw];
            endpoint.lastSeen = scan_;
            BOOL muted{};
            if (!endpoint.volume || FAILED(endpoint.volume->GetMute(&muted))) {
                endpoint.attach(output_volume(*device.Get()), notifications_->volume_notifications());
                check(endpoint.volume->GetMute(&muted));
            }
            if (!muted) {
                auto name = utf8(raw);
                if (std::ranges::find(restore_, name) == restore_.end()) {
                    restore_.push_back(std::move(name));
                    save_audio_recovery(ledger_, restore_);
                }
                check(endpoint.volume->SetMute(TRUE, nullptr));
            }
        }
        std::erase_if(volumes_, [&](const auto& entry) { return entry.second.lastSeen != scan_; });
    }

private:
    struct Output {
        ComPtr<IAudioEndpointVolume> volume;
        IAudioEndpointVolumeCallback* notifications{};
        std::uint64_t lastSeen{};

        ~Output() { unsubscribe(); }

        void attach(ComPtr<IAudioEndpointVolume> next, IAudioEndpointVolumeCallback& callback) {
            unsubscribe();
            check(next->RegisterControlChangeNotify(&callback));
            notifications = &callback;
            volume = std::move(next);
        }

        void unsubscribe() {
            if (notifications) volume->UnregisterControlChangeNotify(notifications);
            notifications = nullptr;
        }
    };

    std::filesystem::path ledger_;
    OutputLock lock_;
    ComPtr<IMMDeviceEnumerator> devices_;
    std::optional<EndpointWatch> notifications_;
    std::uint64_t scan_{};
    std::map<std::wstring, Output> volumes_;
    std::vector<std::string> restore_;
};

class Activation final : public RuntimeClass<RuntimeClassFlags<ClassicCom>,
                                              IActivateAudioInterfaceCompletionHandler, FtmBase> {
public:
    explicit Activation(DWORD gameProcess) {
        request.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
        request.ProcessLoopbackParams.TargetProcessId = gameProcess ? gameProcess : GetCurrentProcessId();
        request.ProcessLoopbackParams.ProcessLoopbackMode = gameProcess ? PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE
                                                                      : PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE;
        parameters.vt = VT_BLOB;
        parameters.blob = {sizeof(request), reinterpret_cast<BYTE*>(&request)};
    }

    Handle complete{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    ComPtr<IAudioClient> client;
    HRESULT result = E_UNEXPECTED;
    AUDIOCLIENT_ACTIVATION_PARAMS request{};
    PROPVARIANT parameters{};

    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* operation) override {
        HRESULT activated{};
        ComPtr<IUnknown> object;
        result = operation->GetActivateResult(&activated, &object);
        if (SUCCEEDED(result)) result = activated;
        if (SUCCEEDED(result)) result = object.As(&client);
        SetEvent(complete.value);
        return S_OK;
    }
};

ComPtr<IAudioClient> activate_loopback(std::stop_token stop, DWORD gameProcess) {
    auto completion = Microsoft::WRL::Make<Activation>(gameProcess);
    const StopEvent canceled(stop);
    if (!completion || !completion->complete.value || !canceled)
        throw std::runtime_error("Cannot create an audio activation event");
    if (stop.stop_requested()) return {};
    ComPtr<IActivateAudioInterfaceAsyncOperation> operation;
    check(ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient),
                                      &completion->parameters, completion.Get(), &operation));
    const HANDLE signals[]{canceled.get(), completion->complete.value};
    const auto result = WaitForMultipleObjects(2, signals, FALSE, 2500);
    if (stop.stop_requested()) return {};
    if (result != WAIT_OBJECT_0 + 1)
        throw std::runtime_error("Windows audio activation did not complete");
    check(completion->result);
    return completion->client;
}

constexpr WAVEFORMATEX pcm{WAVE_FORMAT_PCM, 2, audioRate, audioRate * audioFrameBytes, audioFrameBytes, 16, 0};
constexpr DWORD sharedFlags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                              AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;

bool wait_for_audio(HANDLE event, const StopEvent& canceled, HANDLE outputsChanged = nullptr) {
    const HANDLE events[]{canceled.get(), outputsChanged ? outputsChanged : event, event};
    const DWORD count = outputsChanged ? 3 : 2;
    const auto result = WaitForMultipleObjects(count, events, FALSE, INFINITE);
    if (result >= WAIT_OBJECT_0 + count)
        throw std::runtime_error("Cannot wait for Windows audio");
    return outputsChanged && result == WAIT_OBJECT_0 + 1;
}

} // namespace

AudioBuffer::AudioBuffer(int bufferedPackets)
    : samples_(audioPacketBytes * (packetCapacity + bufferedPackets)),
      startBytes_(audioPacketBytes * bufferedPackets) {}

void AudioBuffer::write(std::span<const char> data) {
    if (data.empty()) return;
    std::lock_guard hold(mutex_);
    const auto now = Clock::now();
    discard_stale(now);
    const auto capacity = samples_.size();
    data = data.last(std::min(data.size(), capacity));
    if (size_ > capacity - data.size()) consume(size_ - (capacity - data.size()));
    arrivals_.push_back({data.size(), now});
    const auto tail = (head_ + size_) % capacity;
    const auto first = std::min(data.size(), capacity - tail);
    std::ranges::copy(data.first(first), samples_.begin() + tail);
    std::ranges::copy(data.subspan(first), samples_.begin());
    size_ += data.size();
}

std::size_t AudioBuffer::read(std::span<char> data) {
    std::lock_guard hold(mutex_);
    if (data.empty()) return 0;
    if (!size_) {
        playing_ = false;
        return 0;
    }
    const auto now = Clock::now();
    discard_stale(now);
    // The first packet is already here. If the sender goes silent before
    // the queue fills, release the tail when the last packet would be due.
    if (!playing_ && size_ && size_ < startBytes_) {
        const auto wait = std::chrono::microseconds(
            (startBytes_ - audioPacketBytes) * 1'000'000ULL / (audioRate * audioFrameBytes));
        if (now - arrivals_.front().time < wait) return 0;
    }
    const auto count = std::min(data.size(), size_);
    playing_ = count == data.size();
    if (!count) return 0;
    const auto capacity = samples_.size();
    const auto first = std::min(count, capacity - head_);
    std::ranges::copy_n(samples_.begin() + head_, first, data.begin());
    std::ranges::copy_n(samples_.begin(), count - first, data.begin() + first);
    consume(count);
    return count;
}

void AudioBuffer::consume(std::size_t count) {
    head_ = (head_ + count) % samples_.size();
    size_ -= count;
    while (count && count >= arrivals_.front().bytes) {
        count -= arrivals_.front().bytes;
        arrivals_.pop_front();
    }
    if (count) arrivals_.front().bytes -= count;
}

void AudioBuffer::discard_stale(Clock::time_point now) {
    // Keep at most one additional packet interval beyond the ring's normal audio depth.
    const auto lifetime = std::chrono::milliseconds(
        1000 * (samples_.size() + audioPacketBytes) / (audioRate * audioFrameBytes));
    while (!arrivals_.empty() && now - arrivals_.front().time >= lifetime) {
        consume(arrivals_.front().bytes);
        if (!size_) playing_ = false;
    }
}

void AudioBuffer::clear() {
    std::lock_guard hold(mutex_);
    head_ = 0;
    size_ = 0;
    playing_ = false;
    arrivals_.clear();
}

void AudioRequest::set(bool enabled) {
    std::stop_source cancel(std::nostopstate);
    {
        std::lock_guard hold(mutex_);
        if (enabled_.load() == enabled) return;
        enabled_.store(enabled);
        if (enabled) ++generation_;
        else cancel = active_;
    }
    cancel.request_stop();
    changed_.notify_one();
}

std::optional<AudioRequest::ActiveStream> AudioRequest::wait(std::stop_token stop,
                                                             std::optional<std::uint64_t> failedGeneration) {
    std::unique_lock hold(mutex_);
    if (!changed_.wait(hold, stop, [&] { return enabled() && failedGeneration != generation_; }) ||
        stop.stop_requested()) return std::nullopt;
    active_ = std::stop_source{};
    return ActiveStream{generation_, active_};
}

static void capture_requested_audio(std::stop_token stop, AudioBuffer& audio, const AudioRequest& request,
                          std::atomic<AudioState>& state, const std::filesystem::path& folder,
                          const std::function<void()>& samplesReady, std::uint32_t gameProcess) {
    const Handle event{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    const StopEvent canceled(stop);
    if (!event.value || !canceled) throw std::runtime_error("Cannot create an audio capture event");
    auto client = activate_loopback(stop, gameProcess);
    if (!client || stop.stop_requested() || !request.enabled()) return;
    check(client->Initialize(AUDCLNT_SHAREMODE_SHARED, sharedFlags | AUDCLNT_STREAMFLAGS_LOOPBACK, 0, 0, &pcm, nullptr));
    check(client->SetEventHandle(event.value));
    ComPtr<IAudioCaptureClient> reader;
    check(client->GetService(IID_PPV_ARGS(&reader)));
    if (stop.stop_requested() || !request.enabled()) return;
    // Process loopback taps playback before endpoint mute. Never fall back to audible capture.
    std::optional<MuteOutputs> mute;
    const AudioStream stream(*client.Get());
    if (!gameProcess) {
        mute.emplace(folder);
        mute->silence_active_outputs();
    }
    state.store(AudioState::ready);
    const std::array<char, audioPacketBytes> silence{};
    while (!stop.stop_requested() && request.enabled()) {
        const bool outputsChanged = wait_for_audio(event.value, canceled, mute ? mute->changed() : nullptr);
        if (stop.stop_requested() || !request.enabled()) break;
        if (outputsChanged) mute->silence_active_outputs();
        bool queuedSamples = false;
        for (;;) {
            UINT32 available{};
            check(reader->GetNextPacketSize(&available));
            if (!available || stop.stop_requested() || !request.enabled()) break;
            BYTE* bytes{};
            DWORD flags{};
            UINT32 frames{};
            check(reader->GetBuffer(&bytes, &frames, &flags, nullptr, nullptr));
            if (frames && request.enabled()) {
                auto length = static_cast<std::size_t>(frames) * audioFrameBytes;
                if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                    while (length) {
                        const auto portion = std::min(length, silence.size());
                        audio.write(std::span(silence).first(portion));
                        length -= portion;
                    }
                    queuedSamples = true;
                } else if (bytes) {
                    audio.write({reinterpret_cast<const char*>(bytes), length});
                    queuedSamples = true;
                }
            }
            check(reader->ReleaseBuffer(frames));
        }
        if (queuedSamples && samplesReady) samplesReady();
    }
}

template<class Stream>
static void run_audio(std::stop_token stop, AudioBuffer& audio, AudioRequest& request,
                      std::atomic<AudioState>& state, const std::function<void()>& changed, Stream stream) noexcept {
    std::optional<std::uint64_t> failedGeneration;
    for (;;) {
        std::optional<AudioRequest::ActiveStream> active;
        try {
            active = request.wait(stop, failedGeneration);
            if (!active) return;
            const std::stop_callback endSession(stop, [&] { active->cancellation.request_stop(); });
            state.store(AudioState::starting);
            const Apartment apartment;
            stream(active->cancellation.get_token());
            audio.clear();
            state.store(AudioState::starting);
            if (changed) changed();
        } catch (...) {
            audio.clear();
            if (stop.stop_requested()) return;
            const bool canceled = active && active->cancellation.stop_requested();
            state.store(canceled ? AudioState::starting : AudioState::unavailable);
            if (changed) changed();
            if (!active) return;
            if (!canceled) failedGeneration = active->generation;
        }
    }
}

void capture_remote_audio(std::stop_token stop, AudioBuffer& audio, AudioRequest& request,
                          std::atomic<AudioState>& state, const std::filesystem::path& folder,
                          const std::function<void()>& samplesReady, std::uint32_t gameProcess) noexcept {
    run_audio(stop, audio, request, state, {}, [&](std::stop_token streamStop) {
        capture_requested_audio(streamStop, audio, request, state, folder, samplesReady, gameProcess);
    });
}

static void play_default_output(std::stop_token stop, AudioBuffer& audio, const AudioRequest& request,
                                std::atomic<AudioState>& state, const std::function<void()>& changed,
                                IMMDeviceEnumerator& devices, const EndpointWatch& outputs, const StopEvent& canceled) {
    const Handle event{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    if (!event.value) throw std::runtime_error("Cannot create an audio playback event");
    ComPtr<IMMDevice> output;
    check(devices.GetDefaultAudioEndpoint(eRender, eConsole, &output));
    ComPtr<IAudioClient> client;
    check(output->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr,
                          reinterpret_cast<void**>(client.GetAddressOf())));
    check(client->Initialize(AUDCLNT_SHAREMODE_SHARED, sharedFlags, 0, 0, &pcm, nullptr));
    check(client->SetEventHandle(event.value));
    ComPtr<IAudioRenderClient> writer;
    check(client->GetService(IID_PPV_ARGS(&writer)));
    UINT32 capacity{};
    check(client->GetBufferSize(&capacity));
    if (stop.stop_requested() || !request.enabled()) return;
    const AudioStream stream(*client.Get());
    state.store(AudioState::ready);
    changed();
    while (!stop.stop_requested() && request.enabled()) {
        if (wait_for_audio(event.value, canceled, outputs.changed())) return;
        if (stop.stop_requested() || !request.enabled()) break;
        UINT32 pending{};
        check(client->GetCurrentPadding(&pending));
        const auto frames = capacity - pending;
        if (!frames || stop.stop_requested()) continue;
        BYTE* target{};
        check(writer->GetBuffer(frames, &target));
        const auto size = static_cast<std::size_t>(frames) * audioFrameBytes;
        auto bytes = std::span(reinterpret_cast<char*>(target), size);
        const auto read = request.enabled() ? audio.read(bytes) : 0;
        if (read) std::ranges::fill(bytes.subspan(read), '\0');
        check(writer->ReleaseBuffer(frames, read ? 0 : AUDCLNT_BUFFERFLAGS_SILENT));
    }
}

void play_remote_audio(std::stop_token stop, AudioBuffer& audio, AudioRequest& request,
                       std::atomic<AudioState>& state, const std::function<void()>& changed) noexcept {
    run_audio(stop, audio, request, state, changed, [&](std::stop_token streamStop) {
        const StopEvent canceled(streamStop);
        if (!canceled) throw std::runtime_error("Cannot create an audio playback stop event");
        auto devices = make_enumerator();
        const EndpointWatch outputs(*devices.Get(), OutputWatch::playback);
        try {
            play_default_output(streamStop, audio, request, state, changed, *devices.Get(), outputs, canceled);
        } catch (const AudioError& error) {
            if (error.code != HRESULT_FROM_WIN32(ERROR_NOT_FOUND) && error.code != AUDCLNT_E_DEVICE_INVALIDATED)
                throw;
            state.store(AudioState::unavailable);
            audio.clear();
            changed();
            wait_for_audio(outputs.changed(), canceled);
        }
    });
}

bool restore_audio_outputs(const std::filesystem::path& folder) noexcept {
    try {
        OutputLock lock;
        const auto ledger = recovery_path(folder);
        if (!std::filesystem::exists(ledger)) return true;
        if (!lock.owned) return false;
        Apartment apartment;
        return restore_outputs(*make_enumerator().Get(), ledger).pending.empty();
    } catch (...) {}
    return false;
}

} // namespace fw3::transfer::remote
