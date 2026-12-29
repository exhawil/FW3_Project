#pragma once

#include "remote_frame_timing.hpp"
#include "remote_input_status.hpp"
#include "remote_screen_protocol.hpp"
#include "wifi_direct.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace fw3::transfer { enum class ConnectionPath; }

namespace fw3::transfer::remote {

inline constexpr unsigned short port = 47640;
inline constexpr unsigned short managedPort = 47649;
inline constexpr unsigned short loginPort = 47648;
inline constexpr unsigned short gamePort = 47645;
inline constexpr unsigned short localAppPort = 47646;
inline constexpr std::size_t gameCatalogLimit = 32 * 1024;
inline constexpr std::size_t gameIdLimit = 32;
inline constexpr std::size_t maximumFrame = 8 * 1024 * 1024;
inline constexpr unsigned audioRate = 48'000;
inline constexpr unsigned audioFrameBytes = 4;
inline constexpr unsigned audioPacketBytes = audioRate * audioFrameBytes / 50;
inline constexpr std::array videoRates{8u, 12u, 16u, 24u, 32u, 48u, 64u, 72u, 80u};
inline constexpr unsigned defaultVideoRate = videoRates.back();
inline constexpr unsigned highGameVideoRate = 160; // 40 Mbps at 1920x1080.
[[nodiscard]] constexpr bool valid_game_resolution(unsigned width, unsigned height) noexcept {
    return (width == 1920 && height == 1080) || (width == 2448 && height == 1848) ||
           (width == 1972 && height == 1248);
}
[[nodiscard]] constexpr std::span<const unsigned> video_rate_options(bool lowerRates) {
    return std::span(videoRates).subspan(lowerRates ? 0 : 4);
}
[[nodiscard]] constexpr bool valid_video_rate(unsigned rate, bool lowerRates = false) {
    const auto options = video_rate_options(lowerRates);
    return std::ranges::find(options, rate) != options.end();
}
[[nodiscard]] constexpr bool supports_4k_low_rates(unsigned width, unsigned height) noexcept {
    return width == 3840 && height == 2160;
}
[[nodiscard]] constexpr std::uint32_t video_bitrate(unsigned rate, unsigned width, unsigned height) {
    return static_cast<std::uint32_t>(1'000'000ull * rate * width * height / (3840ull * 2160));
}

enum class View { extended, current, control, game, guestDisplay };
[[nodiscard]] constexpr bool uses_virtual_display(View view) noexcept {
    return view == View::extended || view == View::guestDisplay;
}
enum class CursorShape : unsigned char {
    arrow, text, wait, cross, up, diagonalDown, diagonalUp, horizontal, vertical, move, forbidden, hand,
    progress, help, hidden
};

struct Mode {
    std::uint16_t width{}, height{};
    View view{View::extended};
    std::uint16_t displayScale{};
    bool singleDisplay{};
    bool remoteLogin{};
    unsigned framesPerSecond{60};
    [[nodiscard]] bool valid() const noexcept;
    bool operator==(const Mode&) const = default;
};

inline constexpr Mode windowsAppMode{1920, 1080, View::game};

enum class Message : unsigned char {
    ready = 1, denied, managedRoute, pointer = 4, button, wheel, key, release, keepAlive, status, cursorShape = 12,
    audioControl, audioSamples, audioStatus, videoRate, mediaKey = 18, clipboard, inputStatus = inputStatusMessageId,
    gameCatalog, gameSelect, gamepad, gamepadStatus, gameClockProbe, gameClockReply, timedFrame = timedFrameMessageId,
    linuxText = 28, sourceFps, videoRecovery, relativePointer,
    appMenuPress, appMenu, appMenuSelect, appInputMode
};

enum AppInputMode : unsigned char {
    appAbsolute = 0, appRelative = 2, appNativeGame, appWindowGame,
    appWindowGameRelative, appWindowGameUnavailable
};
inline constexpr unsigned appMenuLimit = 16 * 1024;
enum AppMenuFlags : unsigned char { menuParent = 1, menuDisabled = 2, menuChecked = 4, menuSeparator = 8 };

inline std::int64_t monotonic_microseconds(std::chrono::steady_clock::time_point time) {
    return std::chrono::duration_cast<std::chrono::microseconds>(time.time_since_epoch()).count();
}

struct Outgoing;
class IncomingFrames;
class Channel {
public:
    ~Channel();
    Channel(const Channel&) = delete;
    Channel& operator=(const Channel&) = delete;

    // One reader and one writer may run at the same time. Stopping interrupts both.
    void send(Message type, std::span<const char> payload = {});
    void send_inputs(std::span<const Outgoing> messages);
    // When supplied, video receives timed frames and payload receives all other messages.
    using ReceiveBuffer = std::function<std::vector<char>&(Message, std::size_t)>;
    Message receive(std::vector<char>& payload, std::chrono::microseconds* bodyRead = nullptr,
                    const ReceiveBuffer& buffer = {});
    void send_timed_frame(std::span<const char> payload, const FrameMeasurements& measurements,
                          std::chrono::steady_clock::time_point sendStart);
    void configure_video_transport();
    void send_video_checkpoint();
    [[nodiscard]] bool uses_video_datagrams() const noexcept;
    [[nodiscard]] bool video_needs_key_frame();
    [[nodiscard]] void* video_feedback_event() const noexcept;
    void receive_video_datagrams(std::stop_token stop, IncomingFrames& incoming);
    [[nodiscard]] Mode receive_ready(Mode requested);
    void stop() noexcept;
    [[nodiscard]] std::stop_token stop_token() const noexcept;
    [[nodiscard]] ConnectionPath connection_path() const noexcept;
    [[nodiscard]] int round_trip_millis() const noexcept;
    [[nodiscard]] bool can_switch_source_fps() const noexcept;
    [[nodiscard]] bool can_receive_cursor() const noexcept;
    [[nodiscard]] bool can_stream_audio() const noexcept;
    [[nodiscard]] bool shares_clipboard() const noexcept;
    [[nodiscard]] bool reports_input_status() const noexcept;

private:
    [[nodiscard]] bool has_video() const noexcept;
    [[nodiscard]] bool allows(Message type) const noexcept;
    struct State;
    std::unique_ptr<State> state_;
    explicit Channel(std::unique_ptr<State> state);
    friend std::unique_ptr<Channel> connect(std::wstring_view, std::string_view, const std::filesystem::path&,
                                             Mode, std::stop_token, bool, const std::optional<WifiDirectEndpoint>&);
    friend void listen(const std::filesystem::path&, std::stop_token, const struct HostCallbacks&);
};

struct HostCallbacks {
    std::function<void()> ready;
    std::function<bool(std::string_view)> allowed;
    std::function<void(Channel&, Mode, std::string_view)> session;
    std::function<void(std::wstring_view)> failed;
    bool gamesOnly{};
    bool localApps{};
    bool managedOnly{};
    void* sessionMutex{};
};

[[nodiscard]] std::string device_id(const std::filesystem::path& identityFolder);
[[nodiscard]] bool valid_device_id(std::string_view id);
[[nodiscard]] bool wired_routing_enabled(const std::filesystem::path& identityFolder);
void save_wired_routing(const std::filesystem::path& identityFolder, bool enabled);
[[nodiscard]] std::unique_ptr<Channel> connect(std::wstring_view address, std::string_view expectedId,
                                              const std::filesystem::path& identityFolder,
                                              Mode mode, std::stop_token stop = {}, bool localApps = false,
                                              const std::optional<WifiDirectEndpoint>& directEndpoint = {});
void listen(const std::filesystem::path& identityFolder, std::stop_token stop, const HostCallbacks& callbacks);

} // namespace fw3::transfer::remote
