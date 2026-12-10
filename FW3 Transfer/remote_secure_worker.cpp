#include "remote_secure_protocol.hpp"
#include "remote_input.hpp"
#include "remote_capture.hpp"

#include <d3d11.h>
#include <dxgi1_2.h>
#include <objbase.h>
#include <sddl.h>
#include <wrl/client.h>

#include <cstring>
#include <optional>
#include <span>
#include <vector>

namespace fw3::transfer::remote {
namespace {

using Microsoft::WRL::ComPtr;

void report_input_failure() noexcept {
    const auto eventLog = RegisterEventSourceW(nullptr, serviceName);
    if (!eventLog) return;
    PCWSTR messages[]{L"Windows rejected input on the UAC consent desktop."};
    ReportEventW(eventLog, EVENTLOG_WARNING_TYPE, 0, 2, nullptr, 1, 0, messages, nullptr);
    DeregisterEventSource(eventLog);
}

bool desktop_name(HDESK desktop, PCWSTR expected) {
    wchar_t name[256]{};
    return GetUserObjectInformationW(desktop, UOI_NAME, name, sizeof(name), nullptr) &&
           _wcsicmp(name, expected) == 0;
}

ConsentInput consent_input_status(InputStatus status) noexcept {
    if (status == InputStatus::available) return ConsentInput::available;
    if (status == InputStatus::desktopUnavailable) return ConsentInput::unavailable;
    return ConsentInput::rejected;
}

HWND consent_window() {
    const auto window = GetForegroundWindow();
    DWORD pid{};
    if (!GetWindowThreadProcessId(window, &pid)) return nullptr;
    const SecureHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    wchar_t path[MAX_PATH]{}, expected[MAX_PATH]{};
    auto length = static_cast<DWORD>(std::size(path));
    const auto prefix = GetSystemDirectoryW(expected, static_cast<UINT>(std::size(expected)));
    if (!process || !prefix || prefix + std::size(L"\\consent.exe") > std::size(expected) ||
        !QueryFullProcessImageNameW(process.get(), 0, path, &length)) return nullptr;
    wcscpy_s(expected + prefix, std::size(expected) - prefix, L"\\consent.exe");
    if (_wcsicmp(path, expected) != 0) return nullptr;
    HANDLE token{};
    if (!OpenProcessToken(process.get(), TOKEN_QUERY, &token)) return nullptr;
    const SecureHandle identity(token);
    alignas(TOKEN_USER) BYTE buffer[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]{};
    DWORD needed{};
    if (!GetTokenInformation(token, TokenUser, buffer, sizeof(buffer), &needed) ||
        !IsWellKnownSid(reinterpret_cast<const TOKEN_USER*>(buffer)->User.Sid, WinLocalSystemSid))
        return nullptr;
    return window;
}

class ConsentCapture {
public:
    bool open(HMONITOR monitor) {
        ComPtr<IDXGIFactory1> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;
        for (UINT adapterIndex = 0;; ++adapterIndex) {
            ComPtr<IDXGIAdapter1> adapter;
            if (FAILED(factory->EnumAdapters1(adapterIndex, &adapter))) return false;
            for (UINT outputIndex = 0;; ++outputIndex) {
                ComPtr<IDXGIOutput> output;
                if (FAILED(adapter->EnumOutputs(outputIndex, &output))) break;
                DXGI_OUTPUT_DESC desc{};
                if (FAILED(output->GetDesc(&desc)) || desc.Monitor != monitor) continue;
                ComPtr<IDXGIOutput1> desktop;
                return SUCCEEDED(output.As(&desktop)) &&
                       SUCCEEDED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                           D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
                           &device_, nullptr, &context_)) &&
                       SUCCEEDED(desktop->DuplicateOutput(device_.Get(), &duplication_));
            }
        }
    }

    std::span<std::uint32_t> pixels() noexcept { return pixels_; }

    HRESULT read(ConsentReply& reply) {
        DXGI_OUTDUPL_FRAME_INFO info{};
        ComPtr<IDXGIResource> resource;
        const auto acquired = duplication_->AcquireNextFrame(0, &info, &resource);
        if (FAILED(acquired)) return acquired;
        struct Frame {
            IDXGIOutputDuplication* duplication;
            ~Frame() { duplication->ReleaseFrame(); }
        } frame{duplication_.Get()};
        // A pointer-only update has no new desktop image.
        if (staging_ && !info.LastPresentTime.QuadPart) return DXGI_ERROR_WAIT_TIMEOUT;
        ComPtr<ID3D11Texture2D> texture;
        if (FAILED(resource.As(&texture))) return E_FAIL;
        D3D11_TEXTURE2D_DESC desc{};
        texture->GetDesc(&desc);
        if (!consent_frame_size(desc.Width, desc.Height) || desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM) return E_FAIL;
        if (!staging_) {
            desc.Usage = D3D11_USAGE_STAGING;
            desc.BindFlags = desc.MiscFlags = 0;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(device_->CreateTexture2D(&desc, nullptr, &staging_))) return E_FAIL;
        }
        DXGI_OUTDUPL_DESC duplicationDesc{};
        duplication_->GetDesc(&duplicationDesc);
        const auto rotation = duplicationDesc.Rotation;
        const bool sideways = rotation == DXGI_MODE_ROTATION_ROTATE90 || rotation == DXGI_MODE_ROTATION_ROTATE270;
        reply.width = sideways ? desc.Height : desc.Width;
        reply.height = sideways ? desc.Width : desc.Height;
        pixels_.resize(static_cast<size_t>(reply.width) * reply.height);
        context_->CopyResource(staging_.Get(), texture.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context_->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &mapped))) return E_FAIL;
        for (UINT y = 0; y < desc.Height; ++y) {
            const auto* row = reinterpret_cast<const std::uint32_t*>(
                static_cast<const char*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch);
            if (rotation == DXGI_MODE_ROTATION_IDENTITY || rotation == DXGI_MODE_ROTATION_UNSPECIFIED) {
                std::memcpy(pixels_.data() + static_cast<size_t>(y) * desc.Width, row, desc.Width * sizeof(*row));
                continue;
            }
            for (UINT x = 0; x < desc.Width; ++x) {
                UINT column = desc.Width - 1 - x, line = desc.Height - 1 - y;
                if (rotation == DXGI_MODE_ROTATION_ROTATE90) { column = desc.Height - 1 - y; line = x; }
                if (rotation == DXGI_MODE_ROTATION_ROTATE270) { column = y; line = desc.Width - 1 - x; }
                pixels_[static_cast<size_t>(line) * reply.width + column] = row[x];
            }
        }
        context_->Unmap(staging_.Get(), 0);
        return S_OK;
    }

private:
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<IDXGIOutputDuplication> duplication_;
    ComPtr<ID3D11Texture2D> staging_;
    std::vector<std::uint32_t> pixels_;
};

class ConsentDesktop {
public:
    ~ConsentDesktop() { leave(); }

    std::span<std::uint32_t> pixels() noexcept {
        return capture_ ? capture_->pixels() : std::span<std::uint32_t>{};
    }

    ConsentReply handle(const ConsentRequest& request) {
        const auto desk = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
        if (!desk || !desktop_name(desk, L"Winlogon")) {
            const bool normal = desk && desktop_name(desk, L"Default");
            if (desk) CloseDesktop(desk);
            leave();
            return {normal ? ConsentState::normal : ConsentState::blocked};
        }
        CloseDesktop(desk);
        if (!desktop_) {
            // SendInput also checks the desktop handle's playback access on Winlogon.
            const auto inputDesktop = OpenInputDesktop(0, FALSE,
                DESKTOP_READOBJECTS | DESKTOP_WRITEOBJECTS | DESKTOP_JOURNALPLAYBACK);
            if (!inputDesktop) return {ConsentState::blocked};
            if (!desktop_name(inputDesktop, L"Winlogon") || !SetThreadDesktop(inputDesktop)) {
                CloseDesktop(inputDesktop);
                return {ConsentState::blocked};
            }
            desktop_ = inputDesktop;
        }
        const auto window = consent_window();
        if (!window) {
            clear();
            return {ConsentState::blocked};
        }
        const auto monitor = MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY);
        if (window != window_ || monitor != monitor_) {
            clear();
            window_ = window;
            monitor_ = monitor;
            ++generation_;
        }
        ConsentReply reply{ConsentState::waiting, 0, 0, generation_};
        if (request.command == ConsentCommand::input) {
            const auto type = static_cast<Message>(request.message);
            if (input_ && request.generation == generation_ && request.size <= request.payload.size() &&
                is_consent_input(type) && consent_window() == window_) {
                try {
                    input_->apply(type, {request.payload.data(), request.size});
                    reply.input = consent_input_status(input_->status());
                    if (input_->status() != InputStatus::available && !inputFailureReported_) {
                        report_input_failure();
                        inputFailureReported_ = true;
                    }
                }
                catch (const std::exception&) { input_.reset(); capture_.reset(); }
            }
            return reply;
        }
        if (request.command != ConsentCommand::frame || !consent_frame_size(request.width, request.height))
            return {ConsentState::blocked};
        if (!capture_) {
            capture_.emplace();
            if (!capture_->open(monitor_)) {
                capture_.reset();
                return reply;
            }
        }
        if (input_) reply.input = consent_input_status(input_->status());
        const auto result = capture_->read(reply);
        if (result == DXGI_ERROR_WAIT_TIMEOUT) return reply;
        if (FAILED(result) || consent_window() != window_) {
            clear();
            return {ConsentState::blocked};
        }
        if (!input_) {
            const auto bounds = fit_picture({reply.width, reply.height}, {request.width, request.height});
            input_.emplace(monitor_, Mode{static_cast<std::uint16_t>(request.width),
                                         static_cast<std::uint16_t>(request.height)}, bounds, true);
        }
        reply.input = consent_input_status(input_->status());
        reply.state = ConsentState::frame;
        return reply;
    }

private:
    void clear() noexcept {
        input_.reset();
        capture_.reset();
        inputFailureReported_ = false;
        window_ = nullptr;
        monitor_ = nullptr;
    }

    void leave() noexcept {
        clear();
        if (desktop_ && SetThreadDesktop(original_)) {
            CloseDesktop(desktop_);
            desktop_ = nullptr;
        }
    }

    const HDESK original_ = GetThreadDesktop(GetCurrentThreadId());
    HDESK desktop_{};
    HWND window_{};
    HMONITOR monitor_{};
    std::uint32_t generation_{};
    bool inputFailureReported_{};
    std::optional<ConsentCapture> capture_;
    std::optional<InputTarget> input_;
};

int run_consent_worker(DWORD hostPid, DWORD servicePid, std::wstring_view event) {
    const SecureHandle host(OpenProcess(SYNCHRONIZE, FALSE, hostPid));
    if (!host) return static_cast<int>(GetLastError());
    const SecureHandle service(OpenProcess(SYNCHRONIZE, FALSE, servicePid));
    if (!service) return static_cast<int>(GetLastError());
    const auto readyName = consent_ready_name(event);
    SecureHandle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, readyName.c_str()));
    if (!ready) return static_cast<int>(GetLastError());
    const auto name = secure_pipe_name(event);
    PSECURITY_DESCRIPTOR security{};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"O:SYD:P(A;;GA;;;SY)(A;;0x12019b;;;BA)S:(ML;;NW;;;HI)", SDDL_REVISION_1, &security, nullptr))
        return static_cast<int>(GetLastError());
    SECURITY_ATTRIBUTES access{sizeof(access), security, FALSE};
    const auto handle = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED |
        FILE_FLAG_FIRST_PIPE_INSTANCE, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_REJECT_REMOTE_CLIENTS,
        1, 1 << 20, 4096, 0, &access);
    const auto pipeError = handle == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
    LocalFree(security);
    if (pipeError != ERROR_SUCCESS) return static_cast<int>(pipeError);
    const SecureHandle pipe(handle);
    ConsentPipeIo io;
    if (!io) return ERROR_NOT_ENOUGH_MEMORY;
    if (!SetEvent(ready.get())) return static_cast<int>(GetLastError());
    ready.reset();
    while (ConsentPipeIo::owners_running(host.get(), service.get())) {
        DWORD bytes{};
        if (!ConnectNamedPipe(handle, io.reset())) {
            const auto error = GetLastError();
            if (error == ERROR_NO_DATA) { DisconnectNamedPipe(handle); continue; }
            if (error != ERROR_PIPE_CONNECTED && !io.finish(handle, bytes, INFINITE, host.get(), service.get())) break;
        }
        ULONG client{};
        if (GetNamedPipeClientProcessId(handle, &client) && client == hostPid) {
            ConsentDesktop desktop;
            ConsentRequest request;
            try {
                while (io.transfer(handle, false, &request, sizeof(request), INFINITE, host.get(), service.get())) {
                    auto reply = desktop.handle(request);
                    if (!io.transfer(handle, true, &reply, sizeof(reply), 1000, host.get(), service.get())) break;
                    if (reply.state == ConsentState::frame) {
                        const auto pixels = desktop.pixels();
                        if (!io.transfer(handle, true, pixels.data(), static_cast<DWORD>(pixels.size_bytes()),
                                         1000, host.get(), service.get())) break;
                    }
                }
            } catch (const std::exception&) {}
        }
        DisconnectNamedPipe(handle);
    }
    return 0;
}

} // namespace
} // namespace fw3::transfer::remote

int wmain(int argc, wchar_t** argv) {
    using namespace fw3::transfer::remote;
    if (argc != 5 || std::wstring_view(argv[1]) != L"--consent-worker") return ERROR_INVALID_PARAMETER;
    constexpr std::wstring_view prefix = hostEventPrefix;
    const std::wstring_view event = argv[4];
    GUID unique{};
    if (!event.starts_with(prefix) || event.size() != prefix.size() + 38 ||
        FAILED(CLSIDFromString(event.data() + prefix.size(), &unique))) return ERROR_INVALID_PARAMETER;
    HANDLE current{};
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &current)) return static_cast<int>(GetLastError());
    const SecureHandle token(current);
    alignas(TOKEN_USER) BYTE identity[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]{};
    DWORD session{}, needed{};
    if (!GetTokenInformation(current, TokenUser, identity, sizeof(identity), &needed) ||
        !IsWellKnownSid(reinterpret_cast<const TOKEN_USER*>(identity)->User.Sid, WinLocalSystemSid) ||
        !GetTokenInformation(current, TokenSessionId, &session, sizeof(session), &needed) || !session)
        return ERROR_ACCESS_DENIED;
    wchar_t *hostEnd{}, *serviceEnd{};
    const auto host = wcstoul(argv[2], &hostEnd, 10);
    const auto service = wcstoul(argv[3], &serviceEnd, 10);
    DWORD hostSession{}, serviceSession{};
    if (!host || *hostEnd || !service || *serviceEnd ||
        !ProcessIdToSessionId(host, &hostSession) || hostSession != session ||
        !ProcessIdToSessionId(service, &serviceSession) || serviceSession) return ERROR_INVALID_PARAMETER;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    return run_consent_worker(host, service, event);
}
