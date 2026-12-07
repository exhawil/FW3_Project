#include "remote_secure_desktop.hpp"
#include "remote_input.hpp"
#include "remote_presenter.hpp"
#include "remote_secure_protocol.hpp"

#include <aclapi.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <mutex>

namespace fw3::transfer::remote {
namespace {

using Microsoft::WRL::ComPtr;

SecureHandle open_consent_pipe(const std::wstring& name) {
    const auto handle = CreateFileW(name.c_str(), READ_CONTROL | FILE_READ_DATA | FILE_WRITE_DATA | SYNCHRONIZE,
        0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return {};
    SecureHandle pipe(handle);
    PSECURITY_DESCRIPTOR descriptor{};
    PSID owner{};
    if (GetSecurityInfo(handle, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION,
                        &owner, nullptr, nullptr, nullptr, &descriptor) != ERROR_SUCCESS) return {};
    const bool system = owner && IsWellKnownSid(owner, WinLocalSystemSid);
    LocalFree(descriptor);
    if (!system) return {};
    return pipe;
}

bool user_desktop_active() {
    const auto desktop = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!desktop) return false;
    wchar_t name[256]{};
    const bool active = GetUserObjectInformationW(desktop, UOI_NAME, name, sizeof(name), nullptr) &&
                        _wcsicmp(name, L"Default") == 0;
    CloseDesktop(desktop);
    return active;
}

} // namespace

struct SecureDesktop::State {
    State(std::wstring_view event, DisplaySize input, DisplaySize encoded, ID3D11Device& device)
        : name(secure_pipe_name(event)), input(input), encoded(encoded), device(device) {}

    bool exchange(ConsentRequest& request, ConsentReply& reply) {
        if (io.transfer(pipe.get(), true, &request, sizeof(request), 300) &&
            io.transfer(pipe.get(), false, &reply, sizeof(reply), 500)) return true;
        pipe.reset();
        return false;
    }

    bool upload(const ConsentReply& reply) {
        if (!consent_frame_size(reply.width, reply.height)) { pipe.reset(); return false; }
        pixels.resize(static_cast<size_t>(reply.width) * reply.height);
        if (!io.transfer(pipe.get(), false, pixels.data(), static_cast<DWORD>(pixels.size() * sizeof(pixels[0])), 1000)) {
            pipe.reset();
            return false;
        }
        if (!texture || source.width != reply.width || source.height != reply.height) {
            source = {reply.width, reply.height};
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = source.width;
            desc.Height = source.height;
            desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
            desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(device.CreateTexture2D(&desc, nullptr, texture.ReleaseAndGetAddressOf())))
                throw std::runtime_error("Cannot allocate the UAC screen texture");
            scaler.reset();
            if (source.width != encoded.width || source.height != encoded.height)
                scaler = std::make_unique<FrameScaler>(device, source, encoded, fit_picture(source, encoded));
        }
        ComPtr<ID3D11DeviceContext> context;
        device.GetImmediateContext(&context);
        context->UpdateSubresource(texture.Get(), 0, nullptr, pixels.data(), source.width * sizeof(pixels[0]), 0);
        return true;
    }

    const std::wstring name;
    const DisplaySize input, encoded;
    ID3D11Device& device;
    std::mutex mutex;
    SecureHandle pipe;
    ConsentPipeIo io;
    ConsentState desktop{ConsentState::normal};
    std::uint32_t generation{};
    bool shown{}, pending{};
    ULONGLONG nextPoll{};
    DisplaySize source{};
    std::vector<std::uint32_t> pixels;
    ComPtr<ID3D11Texture2D> texture;
    std::unique_ptr<FrameScaler> scaler;
};

SecureDesktop::SecureDesktop(std::wstring_view event, DisplaySize input, DisplaySize encoded, ID3D11Device& device)
    : state_(std::make_unique<State>(event, input, encoded, device)) {}

SecureDesktop::~SecureDesktop() = default;

bool SecureDesktop::read(const std::function<bool(ID3D11Texture2D&)>& consume) {
    auto& state = *state_;
    std::scoped_lock lock(state.mutex);
    const auto now = GetTickCount64();
    if (now >= state.nextPoll) {
        state.nextPoll = now + 80;
        if (!state.pipe) {
            state.pipe = open_consent_pipe(state.name);
            if (!state.pipe) {
                state.nextPoll = now + 1000;
                if (state.desktop != ConsentState::normal && user_desktop_active())
                    state.desktop = ConsentState::normal;
            } else state.generation = 0;
        }
        if (state.pipe) {
            ConsentRequest request{ConsentCommand::frame, state.input.width, state.input.height};
            ConsentReply reply{};
            if (!state.exchange(request, reply)) state.shown = state.pending = false;
            else {
                if (state.generation != reply.generation) {
                    state.generation = reply.generation;
                    state.pending = state.shown = false;
                }
                state.desktop = reply.state;
                if (reply.state == ConsentState::frame) {
                    state.pending = state.upload(reply);
                    if (!state.pending) state.shown = false;
                } else if (reply.state != ConsentState::waiting) {
                    state.pending = state.shown = false;
                    state.scaler.reset();
                    state.texture.Reset();
                    std::vector<std::uint32_t>().swap(state.pixels);
                }
            }
        }
    }
    if (state.pending && consume(state.scaler ? state.scaler->draw(*state.texture.Get()) : *state.texture.Get())) {
        state.shown = true;
        state.pending = false;
    }
    return state.desktop != ConsentState::normal;
}

bool SecureDesktop::forward(Message message, std::span<const char> payload) {
    auto& state = *state_;
    std::scoped_lock lock(state.mutex);
    if (state.desktop == ConsentState::normal) return false;
    ConsentRequest request{ConsentCommand::input, 0, 0, state.generation, static_cast<std::uint8_t>(message)};
    if (state.shown && state.pipe && payload.size() <= request.payload.size() && is_consent_input(message)) {
        request.size = static_cast<std::uint8_t>(payload.size());
        std::ranges::copy(payload, request.payload.begin());
        ConsentReply reply{};
        if (!state.exchange(request, reply) || reply.state != ConsentState::waiting || reply.generation != state.generation)
            state.shown = state.pending = false;
    }
    return true;
}

} // namespace fw3::transfer::remote
