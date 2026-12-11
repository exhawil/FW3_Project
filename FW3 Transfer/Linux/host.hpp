#pragma once

#include "../remote_channel.hpp"

#include <csignal>
#include <memory>
#include <stdexcept>
#include <utility>

#include <openssl/ssl.h>
#include <unistd.h>

namespace fw3::transfer::linux_host {

namespace remote = fw3::transfer::remote;
using remote::Message;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

extern volatile std::sig_atomic_t stopping;

class Fd {
public:
    explicit Fd(int value = -1) : value_(value) {}
    ~Fd() { if (value_ >= 0) ::close(value_); }
    Fd(Fd&& other) noexcept : value_(other.release()) {}
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int get() const { return value_; }
    int release() { return std::exchange(value_, -1); }
private:
    int value_;
};

template<class T, auto Free>
struct Deleter {
    void operator()(T* value) const { Free(value); }
};

template<class T, auto Free>
using Handle = std::unique_ptr<T, Deleter<T, Free>>;

using Key = Handle<EVP_PKEY, EVP_PKEY_free>;
using TlsContext = Handle<SSL_CTX, SSL_CTX_free>;

Key load_identity();
std::filesystem::path data_directory();
std::string fingerprint(EVP_PKEY* key);
TlsContext make_tls_context(EVP_PKEY* key);
bool valid_fingerprint(std::string_view value);
bool desktop_locked();
void wait_for_desktop();

struct ConsentRequired : std::runtime_error {
    using std::runtime_error::runtime_error;
};

inline unsigned read16(std::span<const char> data) {
    return static_cast<unsigned char>(data[0]) | (static_cast<unsigned char>(data[1]) << 8);
}

struct Dimensions {
    unsigned width{}, height{};
};

class VideoLane;
class Connection {
public:
    Connection(SSL_CTX* context, Fd socket);
    ~Connection();
    Dimensions authenticate(EVP_PKEY* identity, std::span<const std::string_view> viewers);
    unsigned frames_per_second() const { return fps_; }
    void send(Message type, std::span<const char> payload = {});
    void send_frame(std::span<const char> payload, const remote::TimedFrameHeader& timing);
    void configure_video_transport();
    [[nodiscard]] bool uses_video_datagrams() const { return video_ != nullptr; }
    [[nodiscard]] bool video_needs_key_frame();
    [[nodiscard]] int video_feedback_fd() const noexcept;
    Message receive(std::vector<char>& payload);
    bool pending() const;
    int fd() const { return socket_.get(); }
private:
    void read(std::span<char> data);
    void write(std::span<const char> data);
    void wait(int result, Clock::time_point deadline);
    Fd socket_;
    Handle<SSL, SSL_free> tls_;
    unsigned fps_{60};
    bool datagramOffered_{};
    std::unique_ptr<VideoLane> video_;
};

struct DmaBuffer {
    Fd fd;
    std::uint32_t size{};
    std::uint64_t modifier{};
};

struct DmaCaptureUnavailable : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Frame {
    std::vector<unsigned char> pixels;
    std::shared_ptr<const unsigned char> mappedPixels;
    std::shared_ptr<const DmaBuffer> dma;
    std::uint32_t dmaOffset{};
    Dimensions size;
    unsigned stride{}, format{}, sequence{};
    Clock::time_point captured;
    const unsigned char* data() const {
        return mappedPixels ? mappedPixels.get() : pixels.empty() ? nullptr : pixels.data();
    }
};

class CaptureCadence {
public:
    explicit CaptureCadence(unsigned fps) : interval_(fps == 30 ? 33'333 : 16'667) {}
    bool accept(Clock::time_point captured) {
        using namespace std::chrono_literals;
        if (captured + 750us < next_) return false;
        if (captured > next_ + interval_) next_ = captured;
        next_ += interval_;
        return true;
    }
private:
    std::chrono::microseconds interval_;
    Clock::time_point next_{};
};

class Desktop {
public:
    Desktop();
    ~Desktop();
    void start(bool rememberSharing);
    void start_remote_display(Dimensions size, std::span<const std::uint64_t> modifiers);
    void use_shared_memory_capture();
    void set_active(bool active);
    bool open() const;
    int fd() const;
    bool take(Frame& frame);
    void input(Message type, std::span<const char> data, Dimensions output, Dimensions source);
    void release_input();
private:
    struct State;
    std::unique_ptr<State> state_;
};

class Encoder {
public:
    struct Packet {
        std::span<const char> bytes;
        Clock::time_point captured, started;
        unsigned sequence{};
    };
    Encoder(Dimensions size, unsigned rate, unsigned fps = 60);
    ~Encoder();
    std::vector<std::uint64_t> capture_dma_modifiers() const;
    std::optional<Packet> encode(const Frame& frame);
    std::optional<Packet> drain_due(Clock::time_point now);
    Clock::time_point deadline() const;
private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::linux_host
