#pragma once

#include "../remote_channel.hpp"

#include <csignal>
#include <poll.h>
#include <cstring>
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
void install_signals();
void wait_events(std::span<pollfd> events, Clock::time_point deadline = Clock::time_point::max());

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

// A single bounded read may contain multiple controls or only a prefix.
// Leave incomplete input buffered so it cannot stall the media loop.
class ControlStream {
public:
    static constexpr unsigned burst = 16;
    static constexpr std::size_t maxBody = 1024;
    explicit ControlStream(bool local = false) : local_(local) {}
    ~ControlStream() { OPENSSL_cleanse(bytes_.data(), bytes_.size()); }
    ControlStream(const ControlStream&) = delete;
    ControlStream& operator=(const ControlStream&) = delete;

    bool ready() const {
        if (!end_) return false;
        if (Clock::now() >= expires_) throw std::runtime_error("Incomplete control timed out");
        if (end_ - begin_ < 5) return false;
        const auto header = std::span(bytes_).subspan(begin_, 5);
        const auto size = read16(header.subspan(1));
        const auto type = static_cast<Message>(header[0]);
        if (header[3] || header[4] || !valid_size(type, size))
            throw std::runtime_error("Invalid control message");
        return end_ - begin_ >= 5 + size;
    }

    std::span<char> writable() {
        if (begin_) {
            std::memmove(bytes_.data(), bytes_.data() + begin_, end_ - begin_);
            OPENSSL_cleanse(bytes_.data() + end_ - begin_, begin_);
            end_ -= begin_;
            begin_ = 0;
        }
        return std::span(bytes_).subspan(end_);
    }
    void commit(std::size_t n) {
        if (!n || n > bytes_.size() - end_) throw std::runtime_error("Invalid control read");
        if (!end_) expires_ = Clock::now() + (local_ ? 4s : 8s);
        end_ += n;
    }
    Message take(std::vector<char>& body) {
        if (!ready()) throw std::runtime_error("Incomplete control");
        const auto header = std::span(bytes_).subspan(begin_, 5);
        const auto type = static_cast<Message>(header[0]);
        const auto size = read16(header.subspan(1));
        auto data = bytes_.data() + begin_ + 5;
        if ((type == Message::linuxText || type == Message::audioControl) && data[0] != 0 && data[0] != 1)
            throw std::runtime_error("Invalid control action");
        body.assign(data, data + size);
        if (type == Message::linuxText) OPENSSL_cleanse(data, size);
        begin_ += 5 + size;
        if (begin_ == end_) begin_ = end_ = 0;
        else expires_ = Clock::now() + (local_ ? 4s : 8s);
        return type;
    }
private:
    bool valid_size(Message type, unsigned size) const {
        switch (type) {
        case Message::pointer: return size == 4;
        case Message::wheel: case Message::key: return size == 3;
        case Message::button: case Message::mediaKey: return size == 2;
        case Message::videoRate: case Message::sourceFps: case Message::audioControl: return size == 1;
        case Message::linuxText: return size > 0 && size <= maxBody;
        case Message::keepAlive: case Message::release: return size == 0;
        case Message::videoRecovery: return local_ && size == 0;
        default: return false;
        }
    }
    std::array<char, 4096> bytes_;
    std::size_t begin_{}, end_{};
    Clock::time_point expires_{};
    bool local_;
};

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
    void send_video_checkpoint();
    [[nodiscard]] bool uses_video_datagrams() const { return video_ != nullptr; }
    [[nodiscard]] bool video_needs_key_frame();
    [[nodiscard]] int video_feedback_fd() const noexcept;
    Message receive(std::vector<char>& payload);
    std::optional<Message> try_receive(std::vector<char>& payload);
    bool pending() const;
    int fd() const { return socket_.get(); }
private:
    void read(std::span<char> data);
    void write(std::span<const char> data);
    void wait(int result, Clock::time_point deadline);
    Fd socket_;
    Handle<SSL, SSL_free> tls_;
    ControlStream input_;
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
    void request_key_frame() noexcept;
    std::vector<std::uint64_t> capture_dma_modifiers() const;
    std::optional<Packet> encode(const Frame& frame);
    std::optional<Packet> drain_due(Clock::time_point now);
    Clock::time_point deadline() const;
private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::linux_host
