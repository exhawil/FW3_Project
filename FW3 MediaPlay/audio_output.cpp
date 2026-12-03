#include "audio_output.hpp"

#include <functiondiscoverykeys_devpkey.h>
#include <memory>
#include <utility>

namespace fw3::media {
namespace {
using Microsoft::WRL::ComPtr;

HRESULT create_enumerator(ComPtr<IMMDeviceEnumerator>& enumerator) {
    return CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                            IID_PPV_ARGS(&enumerator));
}

std::wstring endpoint_id(IMMDevice& device) {
    PWSTR id{};
    const auto result = device.GetId(&id);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> ownId(id, CoTaskMemFree);
    return FAILED(result) || !id ? std::wstring{} : std::wstring(id);
}

std::wstring default_id(IMMDeviceEnumerator& enumerator) {
    ComPtr<IMMDevice> device;
    if (FAILED(enumerator.GetDefaultAudioEndpoint(eRender, eMultimedia, &device))) return {};
    return endpoint_id(*device.Get());
}
}

bool AudioOutput::available() const noexcept {
    DWORD state{};
    return device && SUCCEEDED(device->GetState(&state)) && (state & DEVICE_STATE_ACTIVE);
}

HRESULT list_audio_outputs(std::vector<AudioOutput>& outputs, std::wstring* defaultId) {
    outputs.clear();
    if (defaultId) defaultId->clear();
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDeviceCollection> devices;
    UINT count{};
    auto result = create_enumerator(enumerator);
    if (SUCCEEDED(result)) result = enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices);
    if (SUCCEEDED(result)) result = devices->GetCount(&count);
    if (FAILED(result)) return result;
    if (defaultId) *defaultId = default_id(*enumerator.Get());
    outputs.reserve(count);
    for (UINT index = 0; index < count; ++index) {
        AudioOutput output;
        if (FAILED(devices->Item(index, &output.device))) continue;
        output.id = endpoint_id(*output.device.Get());
        if (output.id.empty()) continue;
        ComPtr<IPropertyStore> properties;
        if (SUCCEEDED(output.device->OpenPropertyStore(STGM_READ, &properties))) {
            PROPVARIANT name{};
            if (SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &name)) &&
                name.vt == VT_LPWSTR && name.pwszVal) output.name = name.pwszVal;
            PropVariantClear(&name);
        }
        outputs.push_back(std::move(output));
    }
    return S_OK;
}

std::wstring default_audio_endpoint() {
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(create_enumerator(enumerator))) return {};
    return default_id(*enumerator.Get());
}

std::optional<AudioOutput> find_audio_output(const wchar_t* id) {
    if (!id || !*id) return {};
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMEndpoint> endpoint;
    AudioOutput output;
    EDataFlow flow{};
    if (FAILED(create_enumerator(enumerator)) || FAILED(enumerator->GetDevice(id, &output.device)) ||
        !output.available() || FAILED(output.device.As(&endpoint)) || FAILED(endpoint->GetDataFlow(&flow)) ||
        flow != eRender) return {};
    output.id = endpoint_id(*output.device.Get());
    if (output.id.empty()) return {};
    return output;
}

}
