#include "host.hpp"
#include "login_enrollment.hpp"
#include "presence.hpp"
#include "session_worker.hpp"
#include "speaker_capture.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>

namespace fw3::transfer::linux_host {

namespace {

void usage(std::ostream& output) {
    output << "FW3 Transfer Linux remote host\n"
              "  fw3lan remote-id\n"
              "  fw3lan remote-host <viewer-key>... [--bind <LAN-IPv4>] [--name <device-name>]\n"
              "                     [--remember-sharing] [--wait-for-desktop]\n"
              "  fw3lan remote-login-host <viewer-key>... --bind <LAN-IPv4> [--name <device-name>]\n"
              "  fw3lan --help\n"
              "\nThe host shares one monitor after desktop portal approval. Default bind is 127.0.0.1.\n";
}

Fd bind_address(in_addr address, unsigned short port = remote::port) {
    sockaddr_in endpoint{};
    endpoint.sin_family = AF_INET;
    endpoint.sin_port = htons(port);
    endpoint.sin_addr = address;
    Fd fd(socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
    const int yes = 1;
    if (fd.get() < 0 || setsockopt(fd.get(), SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) < 0 ||
        bind(fd.get(), reinterpret_cast<const sockaddr*>(&endpoint), sizeof(endpoint)) < 0)
        throw std::runtime_error(std::string("Could not bind TCP ") + std::to_string(port) +
                                 ": " + std::strerror(errno));
    return fd;
}

Frame first_frame(Desktop& desktop, Connection& viewer) {
    const auto deadline = Clock::now() + 6s;
    while (!stopping && desktop.open() && Clock::now() < deadline) {
        Frame frame;
        if (desktop.take(frame)) return frame;
        std::array<pollfd, 2> fds{{{desktop.fd(), POLLIN, 0}, {viewer.fd(), 0, 0}}};
        wait_events(fds, deadline);
        if (fds[1].revents & (POLLHUP | POLLERR | POLLNVAL)) throw std::runtime_error("Viewer disconnected");
    }
    throw std::runtime_error("No PipeWire desktop frame arrived");
}

Dimensions fit(Dimensions source, Dimensions limit) {
    const auto scale = std::min({1.0, double(limit.width) / source.width, double(limit.height) / source.height});
    return {std::max(2u, static_cast<unsigned>(source.width * scale) & ~1u),
            std::max(2u, static_cast<unsigned>(source.height * scale) & ~1u)};
}

std::uint32_t micros(Clock::duration duration) {
    return static_cast<std::uint32_t>(std::clamp<std::int64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(duration).count(), 0, UINT32_MAX));
}

std::unique_ptr<Presence> start_presence(EVP_PKEY* key, const std::string& address, const std::string& name, bool login) {
    try {
        auto presence = std::make_unique<Presence>(key, address, name, login);
        presence->start();
        return presence;
    } catch (const std::exception& error) {
        std::cerr << "Device discovery unavailable: " << error.what() << '\n';
        return {};
    }
}

void stream(Desktop& desktop, Connection& viewer, Presence* presence, Dimensions requested) {
    Frame frame = first_frame(desktop, viewer);
    const auto dimensions = fit(frame.size, requested);
    const std::array ready{static_cast<char>(dimensions.width), static_cast<char>(dimensions.width >> 8),
                           static_cast<char>(dimensions.height), static_cast<char>(dimensions.height >> 8)};
    viewer.send(Message::ready, ready);
    viewer.configure_video_transport();
    const auto valid_rate = [&](unsigned rate) {
        return remote::valid_video_rate(rate, remote::supports_4k_low_rates(dimensions.width, dimensions.height));
    };
    std::vector<char> payload;
    if (viewer.receive(payload) != Message::videoRate || !valid_rate(static_cast<unsigned char>(payload[0])))
        throw std::runtime_error("Invalid initial video bitrate");
    auto rate = static_cast<unsigned char>(payload[0]);
    auto fps = viewer.frames_per_second();
    CaptureCadence cadence(fps);
    auto encoder = std::make_unique<Encoder>(dimensions, rate, fps);
    SpeakerCapture speaker;
    viewer.send(Message::videoRate, payload);
    auto sendBy = Clock::now() + 2s;
    remote::IdleFrameCheckpoints idle;
    auto lastSend = Clock::duration::zero();
    unsigned lastSequence = frame.sequence - 1;
    std::uint32_t captured{}, skipped{};
    bool haveFrame = true;
    while (!stopping && desktop.open()) {
        bool refreshFrame{};
        std::array<pollfd, 6> fds{{{viewer.fd(), POLLIN, 0}, {desktop.fd(), POLLIN, 0},
            {presence ? presence->socket() : -1, POLLIN, 0},
            {presence ? presence->network_changes() : -1, POLLIN, 0}, {speaker.fd(), POLLIN, 0},
            {viewer.video_feedback_fd(), POLLIN, 0}}};
        const bool bufferedInput = viewer.pending();
        if (!haveFrame) {
            const auto deadline = idle.deadline(std::min(sendBy, encoder->deadline()));
            wait_events(fds, bufferedInput ? Clock::time_point{} : deadline);
            if (stopping || !desktop.open()) break;
        }
        if (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) return;
        const bool readable = bufferedInput || (fds[0].revents & POLLIN);
        for (unsigned i = 0; readable && i < ControlStream::burst && (!i || viewer.pending()); ++i) {
            const auto message = viewer.try_receive(payload);
            if (!message) break;
            const auto type = *message;
            if (type == Message::videoRate) {
                const auto nextRate = static_cast<unsigned char>(payload[0]);
                if (nextRate != rate && valid_rate(nextRate)) {
                    encoder = std::make_unique<Encoder>(dimensions, nextRate, fps);
                    rate = nextRate;
                    cadence = CaptureCadence(fps);
                    refreshFrame = true;
                }
                const char accepted = static_cast<char>(rate);
                viewer.send(Message::videoRate, {&accepted, 1});
            } else if (type == Message::sourceFps) {
                const auto requestedFps = static_cast<unsigned char>(payload[0]);
                if ((requestedFps == 30 || requestedFps == 60) && requestedFps != fps) {
                    try {
                        encoder = std::make_unique<Encoder>(dimensions, rate, requestedFps);
                        fps = requestedFps;
                        cadence = CaptureCadence(fps);
                        refreshFrame = true;
                    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; }
                }
                const char accepted = static_cast<char>(fps);
                viewer.send(type, {&accepted, 1});
            } else if (type == Message::audioControl) {
                speaker.enable(payload[0] != 0);
            } else if (type != Message::keepAlive) {
                desktop.input(type, payload, dimensions, frame.size);
                if (type == Message::linuxText) OPENSSL_cleanse(payload.data(), payload.size());
            }
            if (refreshFrame || type == Message::linuxText) break;
        }
        if (fds[1].revents & POLLIN) haveFrame = desktop.take(frame);
        if (viewer.video_needs_key_frame()) {
            encoder->request_key_frame();
            cadence = CaptureCadence(fps);
            refreshFrame = true;
        }
        if (refreshFrame && !haveFrame && (frame.data() || frame.dma)) {
            frame.captured = Clock::now();
            haveFrame = true;
        }
        if (fds[2].revents & POLLIN) presence->receive();
        if (fds[3].revents & POLLIN) presence->network_changed();
        if (speaker.fd() == fds[4].fd && fds[4].revents) speaker.dispatch();
        if (const auto state = speaker.state_change()) viewer.send(Message::audioStatus, {&*state, 1});
        speaker.drain([&](auto samples) { viewer.send(Message::audioSamples, samples); });
        const auto packet = haveFrame && (fps == 60 || cadence.accept(frame.captured))
            ? encoder->encode(frame) : encoder->drain_due(Clock::now());
        if (packet && !packet->bytes.empty()) {
            const auto sendStart = Clock::now();
            const auto updates = packet->sequence - lastSequence;
            captured += updates;
            if (updates) skipped += updates - 1;
            const auto captureTime = static_cast<std::uint32_t>(remote::monotonic_microseconds(packet->captured));
            const remote::TimedFrameHeader timing{{captured, skipped, captureTime, micros(sendStart - packet->started),
                micros(packet->started - packet->captured), micros(lastSend)}, remote::monotonic_microseconds(sendStart)};
            viewer.send_frame(packet->bytes, timing);
            lastSend = Clock::now() - sendStart;
            if (viewer.uses_video_datagrams()) idle.sent(Clock::now());
            else sendBy = Clock::now() + 2s;
            lastSequence = packet->sequence;
        }
        haveFrame = false;
        if (idle.take(Clock::now())) viewer.send_video_checkpoint();
        if (Clock::now() >= sendBy) {
            viewer.send(Message::keepAlive);
            sendBy = Clock::now() + 2s;
        }
    }
}

int host(EVP_PKEY* key, std::span<const std::string_view> viewers, const std::string& address,
         const std::string& name, bool rememberSharing) {
    in_addr lan{};
    if (inet_pton(AF_INET, address.c_str(), &lan) != 1 || !lan.s_addr)
        throw std::runtime_error("--bind requires a specific IPv4 address");
    const auto tls = make_tls_context(key);
    const auto listener = bind_address(lan);
    Desktop desktop;
    std::cerr << "Approve screen sharing and remote input on the Linux desktop.\n";
    desktop.start(rememberSharing);
    if (listen(listener.get(), 2) < 0) throw std::runtime_error("Could not start listening for a viewer");
    const auto presence = start_presence(key, address, name, false);
    std::cout << "Listening on " << address << ':' << remote::port << '\n' << std::flush;
    while (!stopping && desktop.open()) {
        std::array<pollfd, 4> fds{{{listener.get(), POLLIN, 0}, {desktop.fd(), POLLIN, 0},
            {presence ? presence->socket() : -1, POLLIN, 0}, {presence ? presence->network_changes() : -1, POLLIN, 0}}};
        wait_events(fds);
        if (stopping || !desktop.open()) break;
        if (fds[1].revents & POLLIN) {
            Frame unused;
            desktop.take(unused);
        }
        if (fds[3].revents & POLLIN) presence->network_changed();
        if (fds[2].revents & POLLIN) presence->receive();
        if (!(fds[0].revents & POLLIN)) continue;
        Fd peer(accept4(listener.get(), nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC));
        if (peer.get() < 0) continue;
        const int yes = 1;
        setsockopt(peer.get(), IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
        bool active = false;
        try {
            Connection connection(tls.get(), std::move(peer));
            const auto dimensions = connection.authenticate(key, viewers);
            std::cerr << "Paired viewer connected over LAN.\n";
            try {
                desktop.set_active(true);
                active = true;
                stream(desktop, connection, presence.get(), dimensions);
            } catch (const std::exception& error) {
                if (!stopping) {
                    try { connection.send(Message::status, std::string_view(error.what()).substr(0, 1024)); }
                    catch (const std::exception&) {}
                }
                throw;
            }
        } catch (const std::exception& error) {
            if (!stopping) std::cerr << "Session ended: " << error.what() << '\n';
        }
        if (active) {
            desktop.set_active(false);
            if (desktop.open()) desktop.release_input();
        }
    }
    return 0;
}

void login_session(Connection& viewer, const char* address, Dimensions size, Presence* presence,
                   LoginEnrollment& enrollment) {
    GdmDisplay display(address);
    const std::array ready{static_cast<char>(size.width), static_cast<char>(size.width >> 8),
                           static_cast<char>(size.height), static_cast<char>(size.height >> 8)};
    viewer.send(Message::ready, ready);
    viewer.configure_video_transport();
    const auto valid_rate = [&](unsigned rate) {
        return remote::valid_video_rate(rate, remote::supports_4k_low_rates(size.width, size.height));
    };
    std::vector<char> fromViewer;
    if (viewer.receive(fromViewer) != Message::videoRate || !valid_rate(static_cast<unsigned char>(fromViewer[0])))
        throw std::runtime_error("Invalid initial video bitrate");
    auto rate = static_cast<unsigned char>(fromViewer[0]);
    auto fps = viewer.frames_per_second();
    viewer.send(Message::videoRate, fromViewer);

    std::optional<GdmSession> session;
    std::unique_ptr<SessionWorker> worker;
    auto restartAt = Clock::now();
    auto frameDeadline = restartAt + 20s;
    auto keepAlive = restartAt + 2s;
    remote::IdleFrameCheckpoints idle;
    bool receivedFrame{}, wantsAudio{}, pendingFpsChange{};
    std::string workerError;
    const auto acknowledgeFps = [&] {
        const char accepted = static_cast<char>(fps);
        viewer.send(Message::sourceFps, {&accepted, 1});
        pendingFpsChange = false;
    };
    while (!stopping) {
        if (display.changed()) {
            auto updated = display.session();
            if (updated && (!session || updated->id != session->id)) {
                worker.reset();
                if (pendingFpsChange) acknowledgeFps();
                session = std::move(updated);
                restartAt = Clock::now();
                frameDeadline = restartAt + 20s;
                receivedFrame = false;
                workerError.clear();
                std::cerr << (session->greeter ? "GDM login screen created." : "Authenticated GNOME session attached.") << '\n';
            }
        }
        if (!receivedFrame && Clock::now() >= frameDeadline)
            throw std::runtime_error(workerError.empty() ? "The graphical login session produced no screen" : workerError);
        if (session && !worker && Clock::now() >= restartAt) {
            worker = std::make_unique<SessionWorker>(*session, size, rate, fps);
            workerError.clear();
            if (wantsAudio && !session->greeter) {
                constexpr char enable = 1;
                worker->pipe().queue_control(Message::audioControl, {&enable, 1});
            }
        }
        const bool canReadViewer = !worker || worker->pipe().accepts_control();
        const auto workerEvents = static_cast<short>(POLLIN | (worker && worker->pipe().has_controls() ? POLLOUT : 0));
        std::array<pollfd, 6> events{{{viewer.fd(), static_cast<short>(canReadViewer ? POLLIN : 0), 0},
            {worker ? worker->pipe().fd() : -1, workerEvents, 0},
            {presence ? presence->socket() : -1, POLLIN, 0}, {presence ? presence->network_changes() : -1, POLLIN, 0},
            // Leave feedback queued until a recovery request can actually be forwarded.
            {enrollment.fd(), POLLIN, 0}, {worker && canReadViewer ? viewer.video_feedback_fd() : -1, POLLIN, 0}}};
        const bool bufferedInput = canReadViewer && viewer.pending();
        const auto packetDeadline = worker ? worker->pipe().receive_deadline() : Clock::time_point::max();
        auto wake = idle.deadline(std::min(keepAlive, packetDeadline));
        if (!receivedFrame) wake = std::min(wake, frameDeadline);
        if (session && !worker) wake = std::min(wake, restartAt);
        wait_events(events, bufferedInput ? Clock::time_point{} : wake);
        if (stopping) break;
        if (events[3].revents & POLLIN) presence->network_changed();
        if (events[2].revents & POLLIN) presence->receive();
        if (events[4].revents & POLLIN) enrollment.receive();
        if (events[0].revents & (POLLHUP | POLLERR | POLLNVAL)) return;
        const bool readable = canReadViewer && (bufferedInput || (events[0].revents & POLLIN));
        for (unsigned i = 0; readable && i < ControlStream::burst && (!i || viewer.pending()); ++i) {
            const auto message = viewer.try_receive(fromViewer);
            if (!message) break;
            const auto type = *message;
            if (type == Message::audioControl) wantsAudio = fromViewer[0] != 0;
            if (type == Message::videoRate && !worker) {
                const auto wanted = static_cast<unsigned char>(fromViewer[0]);
                if (valid_rate(wanted)) rate = wanted;
                const char accepted = static_cast<char>(rate);
                viewer.send(Message::videoRate, {&accepted, 1});
            } else if (type == Message::sourceFps && !worker) {
                const auto wanted = static_cast<unsigned char>(fromViewer[0]);
                if (wanted == 30 || wanted == 60) fps = wanted;
                acknowledgeFps();
            } else if (worker && (type == Message::videoRate || type == Message::sourceFps ||
                       (type == Message::audioControl ? !session->greeter : receivedFrame && type != Message::keepAlive))) {
                if (type == Message::sourceFps) pendingFpsChange = true;
                try { worker->pipe().queue_control(type, fromViewer); }
                catch (const std::exception& error) {
                    workerError = error.what();
                    events[1].revents = POLLHUP;
                }
            }
            if (type == Message::linuxText) OPENSSL_cleanse(fromViewer.data(), fromViewer.size());
            if (worker && (!worker->pipe().accepts_control() || (events[1].revents & POLLHUP))) break;
        }
        // A worker sending a frame may not be reading controls yet. Do not wait for it here.
        if (worker && worker->pipe().accepts_control() && viewer.video_needs_key_frame())
            worker->pipe().queue_control(Message::videoRecovery, {});
        if (worker && worker->pipe().has_controls() && !(events[1].revents & (POLLHUP | POLLERR | POLLNVAL))) {
            try { worker->pipe().flush_controls(); }
            catch (const std::exception& error) {
                workerError = error.what();
                events[1].revents |= POLLHUP;
            }
        }
        if (worker && Clock::now() >= packetDeadline) {
            workerError = "Graphical session packet timed out";
            events[1].revents |= POLLHUP;
        } else if (worker && (events[1].revents & POLLIN)) {
            std::span<const char> fromWorker;
            std::optional<Message> message;
            try { message = worker->pipe().receive(fromWorker); }
            catch (const std::exception& error) {
                workerError = error.what();
                events[1].revents |= POLLHUP;
            }
            if (message == Message::timedFrame) {
                const auto timing = remote::read_timed_frame_header(fromWorker.data());
                if (!timing.valid()) throw std::runtime_error("Invalid graphical session timing");
                viewer.send_frame(std::span(fromWorker).subspan(sizeof(timing)), timing);
                receivedFrame = true;
                if (viewer.uses_video_datagrams()) idle.sent(Clock::now());
                else keepAlive = Clock::now() + 2s;
            } else if (message == Message::videoRate &&
                       valid_rate(static_cast<unsigned char>(fromWorker[0]))) {
                rate = static_cast<unsigned char>(fromWorker[0]);
                viewer.send(Message::videoRate, fromWorker);
            } else if (message == Message::sourceFps &&
                       (fromWorker[0] == 30 || fromWorker[0] == 60)) {
                fps = static_cast<unsigned char>(fromWorker[0]);
                acknowledgeFps();
            } else if (message == Message::audioSamples) {
                if (wantsAudio && !session->greeter) viewer.send(Message::audioSamples, fromWorker);
            } else if (message == Message::audioStatus &&
                       static_cast<unsigned char>(fromWorker[0]) <= 2) {
                if (wantsAudio && !session->greeter) viewer.send(Message::audioStatus, fromWorker);
            } else if (message) {
                if (message == Message::status) workerError.assign(fromWorker.begin(), fromWorker.end());
                events[1].revents |= POLLHUP;
            }
        }
        if (worker && (events[1].revents & (POLLHUP | POLLERR | POLLNVAL))) {
            std::cerr << "Graphical session worker restarting"
                      << (workerError.empty() ? std::string{} : ": " + workerError) << '\n';
            worker.reset();
            if (pendingFpsChange) acknowledgeFps();
            restartAt = Clock::now() + 700ms;
            if (receivedFrame) frameDeadline = restartAt + 15s;
            receivedFrame = false;
        }
        if (idle.take(Clock::now())) viewer.send_video_checkpoint();
        if (Clock::now() >= keepAlive) {
            viewer.send(Message::keepAlive);
            keepAlive = Clock::now() + 2s;
        }
    }
}

void publish_login_key(EVP_PKEY* identity) {
    const auto* runtime = std::getenv("RUNTIME_DIRECTORY");
    if (!runtime || std::string_view(runtime) != "/run/fw3-transfer-login") return;
    const auto destination = std::filesystem::path(runtime) / "host-key";
    const auto staged = destination.string() + ".new";
    {
        std::ofstream file(staged, std::ios::trunc);
        file << fingerprint(identity) << '\n';
        file.close();
        if (!file) throw std::runtime_error("Could not publish the remote login fingerprint");
    }
    std::filesystem::permissions(staged, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write |
        std::filesystem::perms::group_read | std::filesystem::perms::others_read);
    std::filesystem::rename(staged, destination);
}

int login_host(EVP_PKEY* key, std::span<const std::string_view> viewers, const std::string& address,
               const std::string& name) {
    if (geteuid() != 0) throw std::runtime_error("Run the GDM login host as a system service");
    in_addr local{};
    if (inet_pton(AF_INET, address.c_str(), &local) != 1 || !local.s_addr)
        throw std::runtime_error("--bind requires a specific IPv4 address");
    const auto tls = make_tls_context(key);
    const auto listener = bind_address(local, remote::loginPort);
    if (listen(listener.get(), 2) < 0) throw std::runtime_error("Could not listen for remote login");
    publish_login_key(key);
    LoginEnrollment enrollment(fingerprint(key));
    const auto presence = start_presence(key, address, name, true);
    std::cout << "Remote login listening on " << address << ':' << remote::loginPort << '\n' << std::flush;
    while (!stopping) {
        std::array<pollfd, 4> events{{{listener.get(), POLLIN, 0}, {presence ? presence->socket() : -1, POLLIN, 0},
            {presence ? presence->network_changes() : -1, POLLIN, 0}, {enrollment.fd(), POLLIN, 0}}};
        wait_events(events);
        if (stopping) break;
        if (events[2].revents & POLLIN) presence->network_changed();
        if (events[1].revents & POLLIN) presence->receive();
        if (events[3].revents & POLLIN) enrollment.receive();
        if (!(events[0].revents & POLLIN)) continue;
        sockaddr_in remote{};
        socklen_t length = sizeof(remote);
        Fd peer(accept4(listener.get(), reinterpret_cast<sockaddr*>(&remote), &length, SOCK_NONBLOCK | SOCK_CLOEXEC));
        if (peer.get() < 0) continue;
        const int yes = 1;
        setsockopt(peer.get(), IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
        char peerAddress[INET_ADDRSTRLEN]{};
        if (!inet_ntop(AF_INET, &remote.sin_addr, peerAddress, sizeof(peerAddress))) continue;
        try {
            Connection viewer(tls.get(), std::move(peer));
            std::vector<std::string_view> allowed(viewers.begin(), viewers.end());
            for (const auto& id : enrollment.viewers()) allowed.emplace_back(id);
            const auto size = viewer.authenticate(key, allowed);
            try { login_session(viewer, peerAddress, size, presence.get(), enrollment); }
            catch (const std::exception& error) {
                if (!stopping) {
                    try { viewer.send(Message::status, std::string_view(error.what()).substr(0, 1024)); }
                    catch (const std::exception&) {}
                }
                throw;
            }
        } catch (const std::exception& error) {
            if (!stopping) std::cerr << "Remote login ended: " << error.what() << '\n';
        }
    }
    return 0;
}

unsigned number(std::string_view value) {
    unsigned number{};
    const auto result = std::from_chars(value.data(), value.data() + value.size(), number);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size())
        throw std::runtime_error("Invalid session worker argument");
    return number;
}

} // namespace
} // namespace fw3::transfer::linux_host

int main(int argc, char** argv) {
    using namespace fw3::transfer::linux_host;
    try {
        const std::string_view command = argc > 1 ? argv[1] : "--help";
        if (command == "--help" && argc <= 2) {
            usage(std::cout);
            return 0;
        }
        if (command == "remote-id" && argc == 2) {
            std::cout << fingerprint(load_identity().get()) << '\n';
            return 0;
        }
        if (command == "remote-login-enroll" && argc == 4) {
            std::cout << enroll_login_viewer(argv[2], argv[3]) << '\n';
            return 0;
        }
        if (command == "--session-worker" && argc == 7) {
            install_signals();
            return run_session_worker(static_cast<int>(number(argv[2])), {number(argv[3]), number(argv[4])},
                number(argv[5]), number(argv[6]));
        }
        if ((command == "remote-host" || command == "remote-login-host") && argc >= 3) {
            std::string address = "127.0.0.1", name;
            std::vector<std::string_view> viewers;
            bool rememberSharing{}, waitForDesktop{};
            int i = 2;
            for (; i < argc && !std::string_view(argv[i]).starts_with("--"); ++i) {
                if (!valid_fingerprint(argv[i])) throw std::runtime_error("Viewer keys must be 64-digit FW3 fingerprints");
                viewers.emplace_back(argv[i]);
            }
            if (viewers.empty()) throw std::runtime_error("At least one viewer key is required");
            for (; i < argc; ++i) {
                const std::string_view flag = argv[i];
                if (flag == "--bind" && i + 1 < argc) address = argv[++i];
                else if (flag == "--name" && i + 1 < argc) name = argv[++i];
                else if (flag == "--remember-sharing") rememberSharing = true;
                else if (flag == "--wait-for-desktop") waitForDesktop = true;
                else throw std::runtime_error("Unknown or incomplete remote-host option");
            }
            install_signals();
            const auto identity = load_identity();
            if (command == "remote-login-host") return login_host(identity.get(), viewers, address, name);
            if (waitForDesktop) wait_for_desktop();
            while (!stopping) {
                try {
                    host(identity.get(), viewers, address, name, rememberSharing);
                } catch (const std::exception&) {
                    if (!waitForDesktop || stopping || !desktop_locked()) throw;
                }
                if (!waitForDesktop || stopping || !desktop_locked()) break;
                wait_for_desktop();
            }
            return 0;
        }
        usage(std::cerr);
        return 2;
    } catch (const ConsentRequired& error) {
        if (stopping) return 0;
        std::cerr << "fw3lan: " << error.what() << '\n';
        return 78;
    } catch (const std::exception& error) {
        if (stopping) return 0;
        std::cerr << "fw3lan: " << error.what() << '\n';
        return 1;
    }
}
