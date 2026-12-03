#pragma once

#include <windows.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <optional>
#include <string>
#include <vector>

namespace fw3::media {

struct AudioOutput {
    std::wstring id, name;
    Microsoft::WRL::ComPtr<IMMDevice> device;

    bool available() const noexcept;
};

HRESULT list_audio_outputs(std::vector<AudioOutput>& outputs, std::wstring* defaultId = nullptr);
std::wstring default_audio_endpoint();
std::optional<AudioOutput> find_audio_output(const wchar_t* id);

}
