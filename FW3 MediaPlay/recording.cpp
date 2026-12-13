#include "audio_tools.hpp"
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <fstream>
#include <memory>
#include <utility>

namespace fw3::media {
namespace {
bool capture(std::stop_token stop, bool loopback, const std::filesystem::path& path) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IMMDeviceEnumerator> devices;
    ComPtr<IMMDevice> device;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> source;
    WAVEFORMATEX* raw{};
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&devices))) ||
        FAILED(devices->GetDefaultAudioEndpoint(loopback ? eRender : eCapture, eMultimedia, &device)) ||
        FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr, &client)) ||
        FAILED(client->GetMixFormat(&raw))) return false;
    std::unique_ptr<WAVEFORMATEX, decltype(&CoTaskMemFree)> format(raw, CoTaskMemFree);
    const DWORD flags = loopback ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0;
    if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 10000000, 0, raw, nullptr)) ||
        FAILED(client->GetService(IID_PPV_ARGS(&source)))) return false;
    std::ofstream file(path, std::ios::binary);
    if (!file) return false;
    const auto write = [&](DWORD n) { file.write(reinterpret_cast<const char*>(&n), 4); };
    file.write("RIFF", 4);
    write(0);
    file.write("WAVEfmt ", 8);
    const DWORD fmtSize = sizeof(WAVEFORMATEX) + raw->cbSize;
    write(fmtSize);
    file.write(reinterpret_cast<const char*>(raw), fmtSize);
    file.write("data", 4);
    write(0);
    if (FAILED(client->Start())) return false;
    DWORD size = 0;
    std::vector<char> silenceBuffer;
    while (!stop.stop_requested()) {
        UINT frames{};
        BYTE* bytes{};
        DWORD state{};
        const auto status = source->GetBuffer(&bytes, &frames, &state, nullptr, nullptr);
        if (status == AUDCLNT_S_BUFFER_EMPTY) {
            Sleep(12);
            continue;
        }
        if (FAILED(status)) break;
        const DWORD count = frames * raw->nBlockAlign;
        if (count > MAXDWORD - 4096 - size) {
            source->ReleaseBuffer(frames);
            break;
        }
        if (state & AUDCLNT_BUFFERFLAGS_SILENT) {
            silenceBuffer.resize(count);
            file.write(silenceBuffer.data(), count);
        } else file.write(reinterpret_cast<const char*>(bytes), count);
        source->ReleaseBuffer(frames);
        if (!file) break;
        size += count;
    }
    client->Stop();
    file.seekp(4);
    write(20 + fmtSize + size);
    file.seekp(24 + fmtSize);
    write(size);
    file.close();
    return file.good() && size;
}
}
void Recorder::start(HWND owner, bool loopback, std::filesystem::path path) {
    if (active()) return;
    worker_ = std::jthread([this, owner, loopback, path = std::move(path)](std::stop_token stop) {
        const auto com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        auto temp = path;
        temp += L".part";
        try {
            if (!std::filesystem::exists(temp)) {
                if (capture(stop, loopback, temp) && MoveFileW(temp.c_str(), path.c_str())) result_ = path;
                else DeleteFileW(temp.c_str());
            }
        } catch (...) {}
        if (SUCCEEDED(com)) CoUninitialize();
        PostMessageW(owner, recording_done, 0, 0);
    });
}
std::filesystem::path Recorder::finish() {
    if (worker_.joinable()) worker_.join();
    return std::exchange(result_, {});
}
}
