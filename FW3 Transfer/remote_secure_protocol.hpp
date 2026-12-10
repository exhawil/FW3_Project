#pragma once

#include "remote_service_protocol.hpp"

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>

namespace fw3::transfer::remote {

inline constexpr wchar_t securePipePrefix[] = L"\\\\.\\pipe\\FW3TransferConsent-v2-";
inline constexpr wchar_t consentExecutable[] = L"FW3TransferConsent.exe";

inline std::wstring secure_pipe_name(std::wstring_view event) {
    return securePipePrefix + std::wstring(event.substr(std::size(hostEventPrefix) - 1));
}

inline std::wstring consent_ready_name(std::wstring_view event) {
    return L"Global\\FW3TransferConsentReady-" + std::wstring(event.substr(std::size(hostEventPrefix) - 1));
}

enum class ConsentCommand : std::uint32_t { frame, input };
enum class ConsentState : std::uint32_t { normal, blocked, waiting, frame };
enum class ConsentInput : std::uint32_t { unavailable, available, rejected };

struct ConsentRequest {
    ConsentCommand command{};
    std::uint32_t width{}, height{};
    std::uint32_t generation{};
    std::uint8_t message{}, size{};
    std::array<char, 4> payload{};
};

struct ConsentReply {
    ConsentState state{};
    std::uint32_t width{}, height{};
    std::uint32_t generation{};
    ConsentInput input{};
};

inline bool consent_frame_size(std::uint32_t width, std::uint32_t height) {
    return width && height && width <= 8192 && height <= 8192 && width * height <= 8192u * 4320u;
}

struct SecureHandleClose { void operator()(void* handle) const noexcept { CloseHandle(handle); } };
using SecureHandle = std::unique_ptr<void, SecureHandleClose>;

// All endpoints are local and overlapped. Stop waiting when either owning process exits.
class ConsentPipeIo {
public:
    static bool owners_running(HANDLE owner, HANDLE service) noexcept {
        if (owner && service) {
            const HANDLE owners[]{owner, service};
            return WaitForMultipleObjects(2, owners, FALSE, 0) == WAIT_TIMEOUT;
        }
        const auto process = owner ? owner : service;
        return !process || WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    }

    bool finish(HANDLE pipe, DWORD& transferred, DWORD timeout,
                HANDLE owner = nullptr, HANDLE service = nullptr) noexcept {
        if (GetLastError() != ERROR_IO_PENDING || !event_) return false;
        HANDLE signals[3];
        DWORD count{};
        if (owner) signals[count++] = owner;
        if (service) signals[count++] = service;
        const auto completed = WAIT_OBJECT_0 + count;
        signals[count++] = event_.get();
        if (WaitForMultipleObjects(count, signals, FALSE, timeout) == completed)
            return GetOverlappedResult(pipe, &io_, &transferred, FALSE) && owners_running(owner, service);
        CancelIoEx(pipe, &io_);
        GetOverlappedResult(pipe, &io_, &transferred, TRUE);
        return false;
    }

    bool transfer(HANDLE pipe, bool write, void* buffer, DWORD size, DWORD timeout,
                  HANDLE owner = nullptr, HANDLE service = nullptr) noexcept {
        if (!event_) return false;
        auto* cursor = static_cast<char*>(buffer);
        while (size) {
            if (!owners_running(owner, service)) return false;
            DWORD transferred{};
            auto* io = reset();
            const auto amount = (std::min)(size, 1UL << 20);
            const bool complete = write ? WriteFile(pipe, cursor, amount, &transferred, io)
                                        : ReadFile(pipe, cursor, amount, &transferred, io);
            if ((!complete && !finish(pipe, transferred, timeout, owner, service)) || !transferred) return false;
            cursor += transferred;
            size -= transferred;
        }
        return owners_running(owner, service);
    }

    OVERLAPPED* reset() noexcept {
        ResetEvent(event_.get());
        io_ = {};
        io_.hEvent = event_.get();
        return &io_;
    }

    explicit operator bool() const noexcept { return static_cast<bool>(event_); }

private:
    SecureHandle event_{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    OVERLAPPED io_{};
};

} // namespace fw3::transfer::remote
