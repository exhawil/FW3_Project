#include "video_lane.hpp"
#include "host.hpp"

#include <cerrno>
#include <netinet/in.h>
#include <netinet/udp.h>
#include <poll.h>
#include <sys/socket.h>

namespace fw3::transfer::linux_host {
namespace {
namespace wire = remote::video_datagram;

class Cipher {
public:
    explicit Cipher(const wire::Key& key) {
        if (!encrypt_ || !decrypt_) return;
        ready_ = EVP_EncryptInit_ex(encrypt_.get(), EVP_aes_256_gcm(), nullptr, key.data(), nullptr) == 1 &&
                 EVP_DecryptInit_ex(decrypt_.get(), EVP_aes_256_gcm(), nullptr, key.data(), nullptr) == 1;
    }

    [[nodiscard]] bool ready() const noexcept { return ready_; }

    bool protect(std::span<const unsigned char> iv, std::span<const char> header, std::span<const char> plain,
                 std::span<char> output, std::span<char> tag) {
        auto* ctx = encrypt_.get();
        int count{}, extra{};
        std::array<unsigned char, 16> empty{};
        auto* target = output.empty() ? empty.data() : reinterpret_cast<unsigned char*>(output.data());
        return ready_ && EVP_EncryptInit_ex(ctx, nullptr, nullptr, nullptr, iv.data()) == 1 &&
               EVP_EncryptUpdate(ctx, nullptr, &count, reinterpret_cast<const unsigned char*>(header.data()),
                                 static_cast<int>(header.size())) == 1 &&
               (plain.empty() || EVP_EncryptUpdate(ctx, target, &count,
                   reinterpret_cast<const unsigned char*>(plain.data()), static_cast<int>(plain.size())) == 1) &&
               EVP_EncryptFinal_ex(ctx, empty.data(), &extra) == 1 &&
               EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, static_cast<int>(tag.size()), tag.data()) == 1;
    }

    bool unprotect(std::span<const unsigned char> iv, std::span<const char> header, std::span<const char> ciphertext,
                   std::span<const char> tag, std::span<char> output) {
        auto* ctx = decrypt_.get();
        int count{}, extra{};
        std::array<unsigned char, 16> empty{};
        auto* target = output.empty() ? empty.data() : reinterpret_cast<unsigned char*>(output.data());
        return ready_ && EVP_DecryptInit_ex(ctx, nullptr, nullptr, nullptr, iv.data()) == 1 &&
               EVP_DecryptUpdate(ctx, nullptr, &count, reinterpret_cast<const unsigned char*>(header.data()),
                                 static_cast<int>(header.size())) == 1 &&
               (ciphertext.empty() || EVP_DecryptUpdate(ctx, target, &count,
                    reinterpret_cast<const unsigned char*>(ciphertext.data()), static_cast<int>(ciphertext.size())) == 1) &&
               EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, static_cast<int>(tag.size()),
                                   const_cast<char*>(tag.data())) == 1 &&
               EVP_DecryptFinal_ex(ctx, empty.data(), &extra) == 1;
    }

private:
    Handle<EVP_CIPHER_CTX, EVP_CIPHER_CTX_free> encrypt_{EVP_CIPHER_CTX_new()};
    Handle<EVP_CIPHER_CTX, EVP_CIPHER_CTX_free> decrypt_{EVP_CIPHER_CTX_new()};
    bool ready_{};
};
} // namespace

struct VideoLane::State {
    State(Fd value, const wire::Key& key) : socket(std::move(value)), codec(key) {}

    bool emit(const wire::Header& header, std::span<const char> payload) {
        std::array<char, wire::datagramSize> packet;
        const auto count = codec.protect(packet, header, payload);
        return count && send_packet(std::span(packet).first(count));
    }

    static bool batch_rejected() noexcept {
        const int error = errno;
        return error == EMSGSIZE || error == EINVAL || error == EOPNOTSUPP || error == EIO;
    }

    bool send_packet(std::span<const char> packet) {
        return ::send(socket.get(), packet.data(), packet.size(), MSG_DONTWAIT | MSG_NOSIGNAL) ==
               static_cast<ssize_t>(packet.size());
    }

    template<class Consume>
    void drain(Consume&& consume) {
        std::array<char, wire::datagramSize> packet;
        std::array<char, wire::fragmentSize> data;
        while (!stopping) {
            sockaddr_storage source{};
            socklen_t length = sizeof(source);
            const auto count = recvfrom(socket.get(), packet.data(), packet.size(), MSG_DONTWAIT | MSG_TRUNC,
                                        reinterpret_cast<sockaddr*>(&source), &length);
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) return;
            if (static_cast<std::size_t>(count) > packet.size()) continue;
            const auto header = codec.unprotect(std::span(packet).first(count), data);
            if (header && !consume(*header, source, length)) return;
        }
    }

    Fd socket;
    wire::PacketCodec<Cipher> codec;
    std::uint64_t frame{}, recoverySequence{};
    wire::FrameCheckpoint checkpoint;
    bool localLoss{};
    std::size_t batchLimit{1};
    wire::RepairProtection protection;
    std::array<wire::PacketCache, 2> cache;
    wire::PacketCache keyCache;
};

VideoLane::VideoLane(std::unique_ptr<State> state) : state_(std::move(state)) {}
VideoLane::~VideoLane() = default;

std::unique_ptr<VideoLane> VideoLane::bind_to(int control, const wire::Key& key) {
    sockaddr_in local{};
    socklen_t size = sizeof(local);
    if (getsockname(control, reinterpret_cast<sockaddr*>(&local), &size) != 0 || local.sin_family != AF_INET)
        return {};
    Fd socket(::socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_UDP));
    if (socket.get() < 0) return {};
    const auto address = reinterpret_cast<const sockaddr*>(&local);
    if (bind(socket.get(), address, sizeof(local)) != 0) {
        if (errno != EADDRINUSE) return {};
        local.sin_port = 0;
        if (bind(socket.get(), address, sizeof(local)) != 0) return {};
    }
    const int bytes = 1024 * 1024;
    setsockopt(socket.get(), SOL_SOCKET, SO_SNDBUF, &bytes, sizeof(bytes));
    auto state = std::make_unique<State>(std::move(socket), key);
    if (!state->codec.ready()) return {};
    constexpr int segment = wire::datagramSize;
    if (setsockopt(state->socket.get(), IPPROTO_UDP, UDP_SEGMENT, &segment, sizeof(segment)) == 0)
        state->batchLimit = wire::dataBatchSize;
    return std::unique_ptr<VideoLane>(new VideoLane(std::move(state)));
}

std::uint16_t VideoLane::port() const noexcept {
    sockaddr_in local{};
    socklen_t size = sizeof(local);
    return getsockname(state_->socket.get(), reinterpret_cast<sockaddr*>(&local), &size) == 0
        ? ntohs(local.sin_port) : 0;
}

bool VideoLane::accept() {
    const auto deadline = Clock::now() + 350ms;
    while (!stopping && Clock::now() < deadline) {
        pollfd descriptor{state_->socket.get(), POLLIN, 0};
        const auto time = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
        const auto status = poll(&descriptor, 1, static_cast<int>(std::max(0ms, time).count()));
        if (status < 0 && errno == EINTR) continue;
        if (status <= 0 || !(descriptor.revents & POLLIN)) return false;
        bool opened{};
        state_->drain([&](const wire::Header& header, const sockaddr_storage& source, socklen_t size) {
            if (header.kind != wire::Kind::open) return true;
            opened = connect(state_->socket.get(), reinterpret_cast<const sockaddr*>(&source), size) == 0;
            return false;
        });
        if (opened) return wire::send_path_probe(*state_, state_->codec, wire::Kind::opened);
    }
    return false;
}

int VideoLane::fd() const noexcept { return state_->socket.get(); }

void VideoLane::send(std::span<const char> payload, const remote::TimedFrameHeader& timing) {
    auto& state = *state_;
    const auto id = ++state.frame;
    const bool keyFrame = wire::is_key_frame(payload);
    auto& cache = keyFrame ? state.keyCache : state.cache[id % state.cache.size()];
    cache.begin(id, sizeof(timing) + payload.size());
    const auto sent = wire::send_cached_frame(state, state.codec, cache, id, timing, payload,
                                              keyFrame, state.protection.active(Clock::now()));
    if (!sent) state.localLoss = true;
}

void VideoLane::checkpoint() {
    state_->checkpoint.send(state_->frame, state_->codec,
        [&](auto packet) { state_->send_packet(packet); });
}

bool VideoLane::needs_key_frame() {
    bool recovery = std::exchange(state_->localLoss, false);
    state_->drain([&](const wire::Header& header, const sockaddr_storage&, socklen_t) {
        if (header.kind == wire::Kind::repair) {
            auto& cache = state_->cache[header.frame % state_->cache.size()];
            if (header.index == wire::wholeFrameReplayIndex) {
                const auto send = [&](auto packet) { return state_->send_packet(packet); };
                if (state_->frame - header.frame <= 1 &&
                    (cache.handle_replay(header.frame, recovery, send) ||
                     state_->keyCache.handle_replay(header.frame, recovery, send)))
                    state_->protection.requested(Clock::now());
                return true;
            }
            auto packet = cache.read(header.frame, header.index);
            if (packet.empty()) packet = state_->keyCache.read(header.frame, header.index);
            if (!packet.empty()) {
                state_->send_packet(packet);
                state_->protection.requested(Clock::now());
            }
        } else if (header.kind == wire::Kind::recover && header.frame > state_->recoverySequence) {
            state_->recoverySequence = header.frame;
            state_->protection.requested(Clock::now());
            recovery = true;
        }
        return true;
    });
    return recovery;
}

} // namespace fw3::transfer::linux_host
