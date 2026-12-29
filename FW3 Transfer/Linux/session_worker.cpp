#include "session_worker.hpp"
#include "speaker_capture.hpp"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <grp.h>
#include <iostream>
#include <poll.h>
#include <pwd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <sys/wait.h>

namespace fw3::transfer::linux_host {
namespace {

void wait_fd(int fd, short event, Clock::time_point deadline) {
    while (!stopping && Clock::now() < deadline) {
        pollfd item{fd, event, 0};
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
        const auto ready = poll(&item, 1, static_cast<int>(std::max(0ms, remaining).count()));
        if (ready > 0 && (item.revents & event)) return;
        if (ready > 0 || (ready < 0 && errno != EINTR)) break;
    }
    throw std::runtime_error("Graphical session worker disconnected or timed out");
}

std::string worker_executable() {
    std::array<char, 4096> path{};
    const auto count = readlink("/proc/self/exe", path.data(), path.size());
    if (count <= 0 || static_cast<std::size_t>(count) >= path.size())
        throw std::runtime_error("Cannot locate the installed FW3 executable");
    const std::filesystem::path executable(std::string(path.data(), count));
    for (auto directory = executable; !directory.empty();) {
        struct stat info{};
        if (stat(directory.c_str(), &info) < 0 || info.st_uid != 0 || (info.st_mode & 0022))
            throw std::runtime_error("Install the remote-login executable in a root-owned system directory");
        const auto parent = directory.parent_path();
        if (parent == directory) break;
        directory = parent;
    }
    return executable.string();
}

std::uint32_t micros(Clock::duration duration) {
    return static_cast<std::uint32_t>(std::clamp<std::int64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(duration).count(), 0, UINT32_MAX));
}

bool valid_rate(unsigned rate, Dimensions size) {
    return remote::valid_video_rate(rate, remote::supports_4k_low_rates(size.width, size.height));
}

std::array<char, 5> session_header(Message type, std::size_t length) {
    return {static_cast<char>(type), static_cast<char>(length), static_cast<char>(length >> 8),
            static_cast<char>(length >> 16), static_cast<char>(length >> 24)};
}

} // namespace

SessionPipe::Control::~Control() {
    if (size && bytes.front() == static_cast<char>(Message::linuxText))
        OPENSSL_cleanse(bytes.data(), size);
}

void SessionPipe::queue_control(Message type, std::span<const char> body) {
    if (body.size() > controlBodyLimit) throw std::runtime_error("Invalid graphical session control");
    const auto header = session_header(type, body.size());
    if (type == Message::pointer && !controls_.empty()) {
        auto& last = controls_.back();
        if (!last.sent && last.bytes.front() == header.front() && last.size == header.size() + body.size()) {
            std::ranges::copy(body, last.bytes.begin() + header.size());
            return;
        }
    }
    if (!accepts_control()) throw std::runtime_error("Graphical session control queue is full");
    auto& control = controls_.emplace_back();
    const auto end = std::ranges::copy(header, control.bytes.begin()).out;
    std::ranges::copy(body, end);
    control.size = header.size() + body.size();
}

void SessionPipe::flush_controls() {
    std::array<iovec, ControlStream::burst> parts;
    while (!controls_.empty()) {
        msghdr message{};
        message.msg_iov = parts.data();
        for (auto& c : controls_) {
            parts[message.msg_iovlen++] = {c.bytes.data() + c.sent, c.size - c.sent};
            if (message.msg_iovlen == parts.size()) break;
        }
        const auto sent = sendmsg(fd(), &message, MSG_DONTWAIT | MSG_NOSIGNAL);
        if (sent < 0 && errno == EINTR) continue;
        if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return;
        if (sent <= 0) throw std::runtime_error("Graphical session worker closed");
        auto left = static_cast<std::size_t>(sent);
        while (left) {
            auto& c = controls_.front();
            const auto used = std::min(left, c.size - c.sent);
            c.sent += used;
            left -= used;
            if (c.sent == c.size) controls_.pop_front();
        }
    }
}

std::optional<Message> SessionPipe::read_control(ControlStream& controls, std::vector<char>& body) {
    if (!controls.ready()) {
        auto buffer = controls.writable();
        const auto n = recv(fd(), buffer.data(), buffer.size(), MSG_DONTWAIT);
        if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) return {};
        if (n <= 0) throw std::runtime_error("Graphical session worker closed");
        controls.commit(n);
        if (!controls.ready()) return {};
    }
    return controls.take(body);
}

void SessionPipe::transfer(std::span<const char> input, std::span<const char> tail) {
    const auto deadline = Clock::now() + 4s;
    while (!input.empty() && !stopping && Clock::now() < deadline) {
        iovec segments[]{{const_cast<char*>(input.data()), input.size()},
                         {const_cast<char*>(tail.data()), tail.size()}};
        msghdr message{};
        message.msg_iov = segments;
        message.msg_iovlen = tail.empty() ? 1 : 2;
        const auto count = sendmsg(fd(), &message, MSG_DONTWAIT | MSG_NOSIGNAL);
        if (count < 0 && errno == EINTR) continue;
        if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            wait_fd(fd(), POLLOUT, deadline);
            continue;
        }
        if (count <= 0) throw std::runtime_error("Graphical session worker closed");
        const auto sent = static_cast<std::size_t>(count);
        const auto head = std::min(sent, input.size());
        input = input.subspan(head);
        tail = tail.subspan(sent - head);
        if (input.empty()) input = std::exchange(tail, {});
    }
    if (!input.empty()) throw std::runtime_error("Graphical session write timed out or stopped");
}

// One header and at most one bounded payload read per poll turn.
std::optional<Message> SessionPipe::receive(std::span<const char>& body) {
    body = {};
    const auto readPart = [&](std::span<char> dest) -> std::size_t {
        const auto n = recv(fd(), dest.data(), dest.size(), MSG_DONTWAIT);
        if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) return 0;
        if (n <= 0) throw std::runtime_error("Graphical session worker closed");
        return n;
    };
    if (headerUsed_ < header_.size()) {
        const auto n = readPart(std::span(header_).subspan(headerUsed_));
        if (!n) return {};
        if (!headerUsed_) deadline_ = Clock::now() + 4s;
        headerUsed_ += n;
        if (headerUsed_ < header_.size()) return {};
        length_ = read16(std::span(header_).subspan(1)) | (read16(std::span(header_).subspan(3)) << 16);
        const auto type = static_cast<Message>(header_[0]);
        const bool valid = type == Message::timedFrame ?
            length_ > sizeof(remote::TimedFrameHeader) && length_ <= remote::maximumFrame + sizeof(remote::TimedFrameHeader) :
            type == Message::audioSamples ? length_ && length_ <= remote::audioPacketBytes && length_ % remote::audioFrameBytes == 0 :
            type == Message::status ? length_ <= 1024 :
            (type == Message::videoRate || type == Message::sourceFps || type == Message::audioStatus) && length_ == 1;
        if (!valid) throw std::runtime_error("Invalid graphical session packet");
    }
    if (received_ < length_) {
        const auto count = std::min<std::size_t>(length_ - received_, 256 * 1024);
        if (storage_.size() < received_ + count) storage_.resize(received_ + count);
        received_ += readPart(std::span(storage_).subspan(received_, count));
        if (received_ < length_) return {};
    }
    body = std::span(storage_).first(length_);
    headerUsed_ = received_ = 0;
    deadline_ = Clock::time_point::max();
    return static_cast<Message>(header_[0]);
}

void SessionPipe::send(Message type, std::span<const char> body) {
    const auto header = session_header(type, body.size());
    transfer(header, body);
}

void SessionPipe::send_frame(std::span<const char> body, const remote::TimedFrameHeader& timing) {
    if (body.empty() || body.size() > remote::maximumFrame) throw std::runtime_error("Invalid captured frame size");
    const auto header = session_header(Message::timedFrame, sizeof(timing) + body.size());
    std::array<char, header.size() + sizeof(timing)> prefix;
    const auto end = std::ranges::copy(header, prefix.begin()).out;
    std::memcpy(end, &timing, sizeof(timing));
    transfer(prefix, body);
}

SessionWorker::SessionWorker(const GdmSession& session, Dimensions size, unsigned rate, unsigned fps) {
    if (geteuid() != 0 || !session.user) throw std::runtime_error("GDM worker requires the system login service");
    const auto executable = worker_executable();
    const auto* account = getpwuid(session.user);
    if (!account || account->pw_uid != session.user) throw std::runtime_error("GDM session user is unavailable");
    const auto group = account->pw_gid;
    const auto runtime = "/run/user/" + std::to_string(session.user);
    char program[] = "fw3lan";
    char command[] = "--session-worker";
    auto width = std::to_string(size.width);
    auto height = std::to_string(size.height);
    auto bitrate = std::to_string(rate);
    auto frameRate = std::to_string(fps);
    auto runtimeEnv = "XDG_RUNTIME_DIR=" + runtime;
    auto busEnv = "DBUS_SESSION_BUS_ADDRESS=unix:path=" + runtime + "/bus";
    auto homeEnv = std::string("HOME=") + account->pw_dir;
    char* env[]{runtimeEnv.data(), busEnv.data(), homeEnv.data(), nullptr};
    int sockets[2]{};
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, sockets) < 0)
        throw std::runtime_error("Cannot open IPC for the graphical session");
    Fd parent(sockets[0]), child(sockets[1]);
    auto channel = std::to_string(child.get());
    char* args[]{program, command, channel.data(), width.data(), height.data(), bitrate.data(),
        frameRate.data(), nullptr};
    pipe_ = std::make_unique<SessionPipe>(std::move(parent));
    const auto proc = fork();
    if (proc < 0) throw std::runtime_error("Cannot launch the graphical session worker");
    if (proc == 0) {
        if (fcntl(child.get(), F_SETFD, 0) < 0 || setgroups(0, nullptr) < 0 ||
            setresgid(group, group, group) < 0 || setresuid(session.user, session.user, session.user) < 0)
            _exit(126);
        execve(executable.c_str(), args, env);
        _exit(127);
    }
    pid_ = proc;
}

SessionWorker::~SessionWorker() {
    pipe_.reset();
    if (!pid_) return;
    const auto pollChild = [&] { return waitpid(pid_, nullptr, WNOHANG); };
    kill(pid_, SIGTERM);
    for (int attempt = 0; attempt < 10; ++attempt) {
        if (pollChild() != 0) return;
        poll(nullptr, 0, 20);
    }
    kill(pid_, SIGKILL);
    while (waitpid(pid_, nullptr, 0) < 0 && errno == EINTR) {}
}

int run_session_worker(int fd, Dimensions size, unsigned rate, unsigned fps) {
    Fd socket(fd);
    ucred peer{};
    socklen_t length = sizeof(peer);
    if (geteuid() == 0 || getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &length) < 0 || peer.uid != 0 ||
        size.width < 320 || size.height < 200 || size.width > 3840 || size.height > 2160 ||
        size.width % 2 || size.height % 2 || !valid_rate(rate, size) || (fps != 30 && fps != 60))
        return 2;
    SessionPipe pipe(std::move(socket));
    try {
        Desktop desktop;
        CaptureCadence cadence(fps);
        auto encoder = std::make_unique<Encoder>(size, rate, fps);
        const auto modifiers = encoder->capture_dma_modifiers();
        desktop.start_remote_display(size, modifiers);
        desktop.set_active(true);
        SpeakerCapture speaker;
        Frame frame;
        std::vector<char> input;
        ControlStream controls(true);
        unsigned lastSequence{};
        std::uint32_t captured{}, skipped{};
        while (!stopping && desktop.open()) {
            bool refreshFrame{};
            std::array<pollfd, 3> events{{{pipe.fd(), POLLIN, 0}, {desktop.fd(), POLLIN, 0}, {speaker.fd(), POLLIN, 0}}};
            const bool buffered = controls.ready();
            wait_events(events, buffered ? Clock::time_point{} : encoder->deadline());
            if (stopping || !desktop.open()) break;
            if (events[0].revents & (POLLERR | POLLHUP | POLLNVAL)) break;
            for (unsigned i = 0; i < ControlStream::burst && (buffered || (events[0].revents & POLLIN)); ++i) {
                const auto message = pipe.read_control(controls, input);
                if (!message) break;
                const auto type = *message;
                if (type == Message::videoRate && input.size() == 1) {
                    const auto nextRate = static_cast<unsigned char>(input[0]);
                    if (valid_rate(nextRate, size) && nextRate != rate) {
                        encoder = std::make_unique<Encoder>(size, nextRate, fps);
                        rate = nextRate;
                        cadence = CaptureCadence(fps);
                        refreshFrame = true;
                    }
                    const char accepted = static_cast<char>(rate);
                    pipe.send(type, {&accepted, 1});
                } else if (type == Message::sourceFps && input.size() == 1) {
                    const auto wanted = static_cast<unsigned char>(input[0]);
                    if ((wanted == 30 || wanted == 60) && wanted != fps) {
                        try {
                            encoder = std::make_unique<Encoder>(size, rate, wanted);
                            fps = wanted;
                            cadence = CaptureCadence(fps);
                            refreshFrame = true;
                        } catch (const std::exception& error) { std::cerr << error.what() << '\n'; }
                    }
                    const char accepted = static_cast<char>(fps);
                    pipe.send(type, {&accepted, 1});
                } else if (type == Message::videoRecovery && input.empty()) {
                    encoder->request_key_frame();
                    cadence = CaptureCadence(fps);
                    refreshFrame = true;
                } else if (type == Message::audioControl && input.size() == 1) {
                    speaker.enable(input[0] != 0);
                } else {
                    desktop.input(type, input, size, size);
                    if (type == Message::linuxText) OPENSSL_cleanse(input.data(), input.size());
                }
                if (refreshFrame || type == Message::linuxText) break;
            }
            if (speaker.fd() == events[2].fd && events[2].revents) speaker.dispatch();
            if (const auto state = speaker.state_change()) pipe.send(Message::audioStatus, {&*state, 1});
            speaker.drain([&](auto samples) { pipe.send(Message::audioSamples, samples); });
            std::optional<Encoder::Packet> packet;
            try {
                const bool capturedFrame = (events[1].revents & POLLIN) && desktop.take(frame);
                const bool cachedFrame = !capturedFrame && refreshFrame && (frame.data() || frame.dma);
                if (cachedFrame) frame.captured = Clock::now();
                packet = (capturedFrame || cachedFrame) && (fps == 60 || cadence.accept(frame.captured))
                    ? encoder->encode(frame) : encoder->drain_due(Clock::now());
            } catch (const DmaCaptureUnavailable& error) {
                std::clog << "DMA-BUF capture unavailable: " << error.what() << '\n';
                frame = {};
                encoder = std::make_unique<Encoder>(size, rate, fps);
                desktop.use_shared_memory_capture();
                continue;
            }
            if (!packet || packet->bytes.empty()) continue;
            const auto sendStart = Clock::now();
            const auto updates = lastSequence ? packet->sequence - lastSequence : 1u;
            captured += updates;
            if (updates) skipped += updates - 1;
            const auto captureTime = static_cast<std::uint32_t>(remote::monotonic_microseconds(packet->captured));
            pipe.send_frame(packet->bytes, {{captured, skipped, captureTime,
                micros(sendStart - packet->started), micros(packet->started - packet->captured), 0},
                remote::monotonic_microseconds(sendStart)});
            lastSequence = packet->sequence;
        }
        if (desktop.open()) desktop.release_input();
    } catch (const std::exception& error) {
        if (stopping) return 0;
        try { pipe.send(Message::status, std::string_view(error.what()).substr(0, 1024)); }
        catch (const std::exception&) {}
        return 1;
    }
    return 0;
}

} // namespace fw3::transfer::linux_host
