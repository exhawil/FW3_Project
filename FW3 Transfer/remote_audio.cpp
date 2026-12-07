#include "remote_audio.hpp"

#include "transfer.hpp"

#include <windows.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <wrl/implements.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <vector>

namespace fw3::transfer::remote {
namespace {

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::FtmBase;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;
using Microsoft::WRL::ClassicCom;
using namespace std::chrono_literals;

void check(HRESULT hr) {
    if (FAILED(hr)) throw std::runtime_error("Cannot use Windows audio");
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

class MuteOutputs {
public:
    explicit MuteOutputs(const std::filesystem::path& folder)
        : ledger_(recovery_path(folder)), devices_(make_enumerator()) {
        if (!lock_.owned) throw std::runtime_error("Another session owns the audio outputs");
        auto recovery = restore_outputs(*devices_.Get(), ledger_);
        if (recovery.failed) throw std::runtime_error("Cannot restore the previous audio output state");
        restore_ = std::move(recovery.pending);
    }

    ~MuteOutputs() {
        try { restore_outputs(*devices_.Get(), ledger_); } catch (...) {}
    }

    void silence_active_outputs() {
        ComPtr<IMMDeviceCollection> active;
        check(devices_->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &active));
        UINT count{};
        check(active->GetCount(&count));
        for (UINT index = 0; index < count; ++index) {
            ComPtr<IMMDevice> device;
            check(active->Item(index, &device));
            LPWSTR raw{};
            check(device->GetId(&raw));
            const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> id(raw, CoTaskMemFree);
            auto& volume = volumes_[raw];
            BOOL muted{};
            if (!volume || FAILED(volume->GetMute(&muted))) {
                volume = output_volume(*device.Get());
                check(volume->GetMute(&muted));
            }
            if (seen_.insert(raw).second && !muted) {
                auto name = utf8(raw);
                if (std::ranges::find(restore_, name) == restore_.end()) {
                    restore_.push_back(std::move(name));
                    save_audio_recovery(ledger_, restore_);
                }
            }
            if (!muted) check(volume->SetMute(TRUE, nullptr));
        }
    }

private:
    std::filesystem::path ledger_;
    OutputLock lock_;
    ComPtr<IMMDeviceEnumerator> devices_;
    std::set<std::wstring> seen_;
    std::map<std::wstring, ComPtr<IAudioEndpointVolume>> volumes_;
    std::vector<std::string> restore_;
};

class Activation final : public RuntimeClass<RuntimeClassFlags<ClassicCom>,
                                              IActivateAudioInterfaceCompletionHandler, FtmBase> {
public:
    Handle complete{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    ComPtr<IAudioClient> client;
    HRESULT result = E_UNEXPECTED;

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
    AUDIOCLIENT_ACTIVATION_PARAMS request{};
    request.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    request.ProcessLoopbackParams.TargetProcessId = gameProcess ? gameProcess : GetCurrentProcessId();
    request.ProcessLoopbackParams.ProcessLoopbackMode = gameProcess ? PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE
                                                                  : PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE;
    PROPVARIANT parameters{};
    parameters.vt = VT_BLOB;
    parameters.blob = {sizeof(request), reinterpret_cast<BYTE*>(&request)};

    auto completion = Microsoft::WRL::Make<Activation>();
    if (!completion || !completion->complete.value) throw std::runtime_error("Cannot create an audio activation event");
    ComPtr<IActivateAudioInterfaceAsyncOperation> operation;
    check(ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient),
                                      &parameters, completion.Get(), &operation));
    if (WaitForSingleObject(completion->complete.value, 2500) != WAIT_OBJECT_0 || stop.stop_requested())
        throw std::runtime_error("Windows audio activation did not complete");
    check(completion->result);
    return completion->client;
}

constexpr WAVEFORMATEX pcm{WAVE_FORMAT_PCM, 2, audioRate, audioRate * audioFrameBytes, audioFrameBytes, 16, 0};
constexpr DWORD sharedFlags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                              AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;

void wait_for_audio(HANDLE event, std::stop_token stop) {
    if (!stop.stop_requested()) {
        const auto result = WaitForSingleObject(event, 100);
        if (result != WAIT_OBJECT_0 && result != WAIT_TIMEOUT) throw std::runtime_error("Cannot wait for Windows audio");
    }
}

} // namespace

void AudioBuffer::write(std::span<const char> data) {
    if (data.empty()) return;
    std::lock_guard hold(mutex_);
    data = data.last(std::min(data.size(), samples_.size()));
    const auto keep = std::min(size_, samples_.size() - data.size());
    if (keep != size_) std::memmove(samples_.data(), samples_.data() + size_ - keep, keep);
    std::ranges::copy(data, samples_.begin() + keep);
    size_ = keep + data.size();
}

std::size_t AudioBuffer::read(std::span<char> data) {
    std::lock_guard hold(mutex_);
    const auto count = std::min(data.size(), size_);
    if (count) {
        std::memcpy(data.data(), samples_.data(), count);
        size_ -= count;
        std::memmove(samples_.data(), samples_.data() + count, size_);
    }
    return count;
}

void AudioBuffer::clear() {
    std::lock_guard hold(mutex_);
    size_ = 0;
}

void capture_remote_audio(std::stop_token stop, AudioBuffer& audio, const std::atomic<bool>& enabled,
                          std::atomic<AudioState>& state, const std::filesystem::path& folder,
                          const std::function<void()>& samplesReady, std::uint32_t gameProcess) noexcept {
    try {
        Apartment apartment;
        const Handle event{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
        if (!event.value) throw std::runtime_error("Cannot create an audio capture event");
        auto client = activate_loopback(stop, gameProcess);
        check(client->Initialize(AUDCLNT_SHAREMODE_SHARED, sharedFlags | AUDCLNT_STREAMFLAGS_LOOPBACK, 0, 0, &pcm, nullptr));
        check(client->SetEventHandle(event.value));
        ComPtr<IAudioCaptureClient> reader;
        check(client->GetService(IID_PPV_ARGS(&reader)));
        check(client->Start());
        if (stop.stop_requested()) return;
        // Process loopback taps playback before endpoint mute. Never fall back to audible capture.
        std::optional<MuteOutputs> mute;
        if (!gameProcess) {
            mute.emplace(folder);
            mute->silence_active_outputs();
        }
        state.store(AudioState::ready);
        auto recheck = std::chrono::steady_clock::now() + 500ms;
        const std::array<char, audioPacketBytes> silence{};
        while (!stop.stop_requested()) {
            wait_for_audio(event.value, stop);
            bool queuedSamples = false;
            for (;;) {
                UINT32 available{};
                check(reader->GetNextPacketSize(&available));
                if (!available || stop.stop_requested()) break;
                BYTE* bytes{};
                DWORD flags{};
                UINT32 frames{};
                check(reader->GetBuffer(&bytes, &frames, &flags, nullptr, nullptr));
                if (enabled.load() && frames) {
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
            if (mute && std::chrono::steady_clock::now() >= recheck) {
                mute->silence_active_outputs();
                recheck = std::chrono::steady_clock::now() + 500ms;
            }
        }
        client->Stop();
    } catch (...) {
        audio.clear();
        if (!stop.stop_requested()) state.store(AudioState::unavailable);
    }
}

void play_remote_audio(std::stop_token stop, AudioBuffer& audio, const std::atomic<bool>& enabled,
                       std::atomic<AudioState>& state, const std::function<void()>& changed) noexcept {
    try {
        Apartment apartment;
        const Handle event{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
        if (!event.value) throw std::runtime_error("Cannot create an audio playback event");
        auto devices = make_enumerator();
        ComPtr<IMMDevice> output;
        check(devices->GetDefaultAudioEndpoint(eRender, eConsole, &output));
        ComPtr<IAudioClient> client;
        check(output->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr,
                              reinterpret_cast<void**>(client.GetAddressOf())));
        check(client->Initialize(AUDCLNT_SHAREMODE_SHARED, sharedFlags, 0, 0, &pcm, nullptr));
        check(client->SetEventHandle(event.value));
        ComPtr<IAudioRenderClient> writer;
        check(client->GetService(IID_PPV_ARGS(&writer)));
        UINT32 capacity{};
        check(client->GetBufferSize(&capacity));
        check(client->Start());
        state.store(AudioState::ready);
        changed();
        while (!stop.stop_requested()) {
            wait_for_audio(event.value, stop);
            UINT32 pending{};
            check(client->GetCurrentPadding(&pending));
            const auto frames = capacity - pending;
            if (!frames || stop.stop_requested()) continue;
            BYTE* target{};
            check(writer->GetBuffer(frames, &target));
            const auto size = static_cast<std::size_t>(frames) * audioFrameBytes;
            auto bytes = std::span(reinterpret_cast<char*>(target), size);
            const auto read = enabled.load() ? audio.read(bytes) : 0;
            if (!enabled.load()) audio.clear();
            if (read) std::ranges::fill(bytes.subspan(read), '\0');
            check(writer->ReleaseBuffer(frames, read ? 0 : AUDCLNT_BUFFERFLAGS_SILENT));
        }
        client->Stop();
    } catch (...) {
        audio.clear();
        if (!stop.stop_requested()) {
            state.store(AudioState::unavailable);
            changed();
        }
    }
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
