#include "relay_wire.hpp"
#include "relay_server.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <mstcpip.h>
#include <ws2tcpip.h>
#include "../wait_stop.hpp"
#else
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {
using namespace fw3::relay;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr size_t workerLimit = 96, waitingLimit = 8;
constexpr size_t presenceLimit = workerLimit / 2;
constexpr auto handshakeLimit = 5s, waitLease = 45s;
constexpr auto idleLimit = 15min;

#ifdef _WIN32
using NativeSocket = SOCKET;
using Poll = WSAPOLLFD;
constexpr NativeSocket invalid = INVALID_SOCKET;
void release(NativeSocket socket) noexcept { closesocket(socket); }
void finish_writing(NativeSocket socket) noexcept { shutdown(socket, SD_SEND); }
bool transient() noexcept { return WSAGetLastError() == WSAEWOULDBLOCK || WSAGetLastError() == WSAEINTR; }
bool nonblocking(NativeSocket socket) noexcept { u_long enabled = 1; return ioctlsocket(socket, FIONBIO, &enabled) == 0; }
int poll_sockets(std::span<Poll> watches, int timeout) noexcept {
    return WSAPoll(watches.data(), static_cast<ULONG>(watches.size()), timeout);
}
struct Network {
    Network() { WSADATA info{}; if (WSAStartup(MAKEWORD(2, 2), &info)) throw std::runtime_error("Winsock initialization failed"); }
    ~Network() { WSACleanup(); }
};
#else
using NativeSocket = int;
using Poll = pollfd;
constexpr NativeSocket invalid = -1;
void release(NativeSocket socket) noexcept { close(socket); }
void finish_writing(NativeSocket socket) noexcept { shutdown(socket, SHUT_WR); }
bool transient() noexcept { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
bool nonblocking(NativeSocket socket) noexcept {
    const auto current = fcntl(socket, F_GETFL);
    return current >= 0 && fcntl(socket, F_SETFL, current | O_NONBLOCK) >= 0;
}
int poll_sockets(std::span<Poll> watches, int timeout) noexcept { return poll(watches.data(), watches.size(), timeout); }
struct Network { Network() { std::signal(SIGPIPE, SIG_IGN); } };
#endif

void keep_presence_alive(NativeSocket socket) {
#ifdef _WIN32
    tcp_keepalive keepalive{1, 30'000, 3'000};
    DWORD returned{};
    WSAIoctl(socket, SIO_KEEPALIVE_VALS, &keepalive, sizeof(keepalive), nullptr, 0, &returned, nullptr, nullptr);
#else
    const int enabled = 1, idle = 30, interval = 3, probes = 5;
    setsockopt(socket, SOL_SOCKET, SO_KEEPALIVE, &enabled, sizeof(enabled));
    setsockopt(socket, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
    setsockopt(socket, IPPROTO_TCP, TCP_KEEPINTVL, &interval, sizeof(interval));
    setsockopt(socket, IPPROTO_TCP, TCP_KEEPCNT, &probes, sizeof(probes));
#endif
}

struct Socket {
    explicit Socket(NativeSocket handle = invalid) noexcept : value(handle) {}
    Socket(Socket&& other) noexcept : value(std::exchange(other.value, invalid)) {}
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    ~Socket() { if (value != invalid) release(value); }
    explicit operator bool() const noexcept { return value != invalid; }
    NativeSocket value;
};

volatile std::sig_atomic_t quitting{};
#ifndef FW3_RELAY_EMBEDDED
void interrupt(int) { quitting = 1; }
#endif

bool wait_socket(NativeSocket socket, short events, Clock::time_point deadline, std::stop_token stop) {
    while (!stop.stop_requested() && Clock::now() < deadline) {
        Poll watch{socket, events, 0};
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
        const int result = poll_sockets({&watch, 1}, static_cast<int>(std::clamp(remaining, 0ms, 100ms).count()));
        if (result > 0) return !(watch.revents & POLLNVAL);
        if (result < 0 && !transient()) return false;
    }
    return false;
}

bool read_exact(NativeSocket socket, std::span<char> bytes, Clock::time_point deadline, std::stop_token stop) {
    while (!bytes.empty() && !stop.stop_requested() && Clock::now() < deadline) {
        const auto count = recv(socket, bytes.data(), static_cast<int>(bytes.size()), 0);
        if (count > 0) bytes = bytes.subspan(static_cast<size_t>(count));
        else if (count == 0 || !transient() || !wait_socket(socket, POLLIN, deadline, stop)) return false;
    }
    return bytes.empty();
}

bool write_exact(NativeSocket socket, std::span<const char> bytes, Clock::time_point deadline, std::stop_token stop) {
    while (!bytes.empty() && !stop.stop_requested() && Clock::now() < deadline) {
        const auto count = send(socket, bytes.data(), static_cast<int>(bytes.size()), 0);
        if (count > 0) bytes = bytes.subspan(static_cast<size_t>(count));
        else if (count == 0 || !transient() || !wait_socket(socket, POLLOUT, deadline, stop)) return false;
    }
    return bytes.empty();
}

Socket bind_listener(const char* address, const char* port) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_NUMERICHOST | AI_NUMERICSERV;
    addrinfo* raw{};
    if (getaddrinfo(address, port, &hints, &raw) != 0) throw std::runtime_error("Expected a numeric bind address and port");
    const std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> addresses(raw, freeaddrinfo);
    for (auto* candidate = raw; candidate; candidate = candidate->ai_next) {
        Socket listener(socket(candidate->ai_family, candidate->ai_socktype, candidate->ai_protocol));
        if (!listener) continue;
        if (candidate->ai_family == AF_INET6 &&
            IN6_IS_ADDR_UNSPECIFIED(&reinterpret_cast<const sockaddr_in6*>(candidate->ai_addr)->sin6_addr)) {
            const int dualStack = 0;
            setsockopt(listener.value, IPPROTO_IPV6, IPV6_V6ONLY,
                       reinterpret_cast<const char*>(&dualStack), sizeof(dualStack));
        }
        const int enabled = 1;
#ifdef _WIN32
        constexpr int option = SO_EXCLUSIVEADDRUSE;
#else
        constexpr int option = SO_REUSEADDR;
#endif
        if (setsockopt(listener.value, SOL_SOCKET, option, reinterpret_cast<const char*>(&enabled), sizeof(enabled)) != 0)
            continue;
        if (bind(listener.value, candidate->ai_addr, static_cast<int>(candidate->ai_addrlen)) == 0 &&
            listen(listener.value, 32) == 0 && nonblocking(listener.value)) return listener;
    }
    throw std::runtime_error("Could not open the relay listener");
}

using Members = std::map<std::string, Key, std::less<>>;
Members read_members(const std::filesystem::path& path) {
#ifdef _WIN32
    const auto handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (handle == INVALID_HANDLE_VALUE) throw std::runtime_error("Could not open the member file");
    const std::unique_ptr<void, decltype(&CloseHandle)> file(handle, CloseHandle);
    std::string contents;
    std::array<char, 4096> buffer{};
    for (;;) {
        DWORD count{};
        if (!ReadFile(file.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr))
            throw std::runtime_error("Could not read the member file");
        if (!count) break;
        contents.append(buffer.data(), count);
    }
    std::istringstream input(std::move(contents));
#else
    std::ifstream input(path);
    if (!input) throw std::runtime_error("Could not open the member file");
#endif
    Members result;
    std::set<Key> used;
    std::string device, token;
    while (input >> device) {
        Key key{};
        if (!(input >> token) || !valid_id(device) || device == anyPeer || !decode_key(token, key) ||
            !used.insert(key).second || !result.emplace(device, key).second)
            throw std::runtime_error("Expected unique device IDs and unique keys, both 64 lowercase hex digits");
    }
    if (!input.eof() || result.empty()) throw std::runtime_error("The member file is empty or unreadable");
    return result;
}

struct ObservedEndpoint {
    DirectAddress address{};
    unsigned port{};
};

std::optional<ObservedEndpoint> observed_endpoint(NativeSocket socket) {
    sockaddr_storage address{};
#ifdef _WIN32
    int length = sizeof(address);
#else
    socklen_t length = sizeof(address);
#endif
    if (getpeername(socket, reinterpret_cast<sockaddr*>(&address), &length) != 0) return {};
    ObservedEndpoint result;
    if (address.ss_family == AF_INET) {
        result.address[10] = result.address[11] = static_cast<char>(255);
        const auto& peer = *reinterpret_cast<const sockaddr_in*>(&address);
        std::memcpy(result.address.data() + 12, &peer.sin_addr, 4);
        result.port = ntohs(peer.sin_port);
    } else if (address.ss_family == AF_INET6) {
        const auto& peer = *reinterpret_cast<const sockaddr_in6*>(&address);
        if (peer.sin6_scope_id) return {};
        std::memcpy(result.address.data(), &peer.sin6_addr, result.address.size());
        result.port = ntohs(peer.sin6_port);
    } else return {};
    return result;
}

struct Connection {
    explicit Connection(Socket accepted) : socket(std::move(accepted)) {}
    Socket socket;
    Request request;
    RequestBytes raw{};
    Key challenge{};
    Key secret{};

    std::string_view device() const { return {request.device.data(), idSize}; }
    std::string_view peer() const { return {request.peer.data(), idSize}; }

    bool authenticate(const Members& members, std::stop_token stop) {
        const auto deadline = Clock::now() + handshakeLimit;
        Key expected{}, received{};
        if (!random_bytes(challenge) || !write_exact(socket.value, challenge, deadline, stop) ||
            !read_exact(socket.value, raw, deadline, stop) || !read_exact(socket.value, received, deadline, stop) ||
            !decode(raw, request)) return false;
        const auto found = members.find(device());
        if (found == members.end() || !proof(found->second, 'C', challenge, raw, {}, expected) ||
            !matches(expected, received)) return false;
        secret = found->second;
        return true;
    }

    bool reply(Reply status, std::string_view peerId, std::stop_token stop) const {
        const auto deadline = Clock::now() + handshakeLimit;
        const auto response = encode(status, peerId);
        Key mac{};
        return proof(secret, 'S', challenge, raw, response, mac) &&
               write_exact(socket.value, response, deadline, stop) &&
               write_exact(socket.value, mac, deadline, stop);
    }
    bool send_offer(const DirectOffer& offer, std::string_view other, std::stop_token stop) const {
        const auto deadline = Clock::now() + handshakeLimit;
        Key mac{};
        return reply(Reply::trial, other, stop) && proof(secret, 'O', challenge, raw, offer, mac) &&
               write_exact(socket.value, offer, deadline, stop) && write_exact(socket.value, mac, deadline, stop);
    }

    std::optional<bool> receive_vote(const DirectOffer& offer, Clock::time_point deadline, std::stop_token stop) const {
        DirectVote vote{};
        Key mac{}, expected{};
        if (!read_exact(socket.value, vote, deadline, stop) || !read_exact(socket.value, mac, deadline, stop) ||
            (vote[0] != 'Y' && vote[0] != 'N') || vote != direct_vote(vote[0] == 'Y', offer) ||
            !proof(secret, 'V', challenge, raw, vote, expected) || !matches(expected, mac)) return {};
        return vote[0] == 'Y';
    }

};

struct Pipe {
    std::array<char, 64 * 1024> bytes;
    size_t begin{}, end{};
    bool eof{};
    bool buffered() const { return begin != end; }
    short receive_event() const { return !eof && !buffered() ? POLLIN : 0; }
    short send_event() const { return buffered() ? POLLOUT : 0; }

    bool read(NativeSocket socket, NativeSocket other, Clock::time_point& last) {
        const auto count = recv(socket, bytes.data(), static_cast<int>(bytes.size()), 0);
        if (count > 0) {
            begin = 0;
            end = static_cast<size_t>(count);
            last = Clock::now();
        } else if (count == 0) {
            eof = true;
            finish_writing(other);
        } else if (!transient()) return false;
        return true;
    }
    bool write(NativeSocket socket, Clock::time_point& last) {
        const auto count = send(socket, bytes.data() + begin, static_cast<int>(end - begin), 0);
        if (count > 0) {
            begin += static_cast<size_t>(count);
            last = Clock::now();
        } else if (count == 0 || !transient()) return false;
        return true;
    }
};

void forward(NativeSocket caller, NativeSocket receiver, std::stop_token stop) {
    Pipe toReceiver, toCaller;
    auto last = Clock::now();
    while (!stop.stop_requested() && Clock::now() - last < idleLimit && !(toReceiver.eof && toCaller.eof)) {
        Poll watches[]{
            {caller, static_cast<short>(toReceiver.receive_event() | toCaller.send_event()), 0},
            {receiver, static_cast<short>(toCaller.receive_event() | toReceiver.send_event()), 0}
        };
        const auto result = poll_sockets(watches, 100);
        if (result < 0 && !transient()) return;
        if (result <= 0) continue;
        const auto left = watches[0].revents, right = watches[1].revents;
        if ((left | right) & (POLLERR | POLLNVAL)) return;
        if (toReceiver.buffered() && (right & POLLOUT) && !toReceiver.write(receiver, last)) return;
        if (toCaller.buffered() && (left & POLLOUT) && !toCaller.write(caller, last)) return;
        if (toReceiver.receive_event() && (left & (POLLIN | POLLHUP)) && !toReceiver.read(caller, receiver, last)) return;
        if (toCaller.receive_event() && (right & (POLLIN | POLLHUP)) && !toCaller.read(receiver, caller, last)) return;
    }
}

struct Waiter {
    explicit Waiter(std::shared_ptr<Connection> value) : connection(std::move(value)) {}
    std::shared_ptr<Connection> connection;
    bool registered{}, claimed{}, invalidated{};
};

using Contacts = std::map<std::string, std::optional<bool>, std::less<>>;
struct Presence {
    std::shared_ptr<Connection> connection;
    Contacts contacts;
};

class Relay {
public:
    explicit Relay(Members members) : members_(std::make_shared<const Members>(std::move(members))) {}

    void update_members(Members replacement) {
        auto snapshot = std::make_shared<const Members>(std::move(replacement));
        {
            std::lock_guard lock(mutex_);
            if (*members_ == *snapshot) return;
            members_ = std::move(snapshot);
            for (auto route = routes_.begin(); route != routes_.end();) {
                std::erase_if(route->second, [&](const auto& waiter) {
                    waiter->invalidated = !authorized(*waiter->connection);
                    return waiter->invalidated;
                });
                if (route->second.empty()) route = routes_.erase(route);
                else ++route;
            }
            std::erase_if(presences_, [&](const auto& entry) { return !authorized(*entry.second->connection); });
            ++presenceRevision_;
        }
        changed_.notify_all();
        presenceChanged_.notify_all();
    }

    void handle(Socket socket, std::stop_token stop) {
        std::shared_ptr<const Members> snapshot;
        {
            std::lock_guard lock(mutex_);
            snapshot = members_;
        }
        auto connection = std::make_shared<Connection>(std::move(socket));
        if (!connection->authenticate(*snapshot, stop)) return;
        snapshot.reset();
        if (connection->request.service == Service::presence) watch_presence(std::move(connection), stop);
        else if (connection->request.role == Role::wait) register_listener(std::move(connection), stop);
        else dial(std::move(connection), stop);
    }
private:
    using Route = std::pair<Service, std::string>;
    std::shared_ptr<const Members> members_;
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::condition_variable_any presenceChanged_;
    std::map<Route, std::vector<std::shared_ptr<Waiter>>> routes_;
    std::map<std::string, std::shared_ptr<Presence>, std::less<>> presences_;
    uint64_t presenceRevision_{};

    // Route selection and authorization share the same mutex as membership updates.
    bool authorized(const Connection& connection) const {
        const auto member = members_->find(connection.device());
        return member != members_->end() && matches(member->second, connection.secret);
    }

    void watch_presence(std::shared_ptr<Connection> connection, std::stop_token stop) {
        if (!connection->reply(Reply::waiting, {}, stop)) return;
        const auto socket = connection->socket.value;
        const auto deadline = Clock::now() + handshakeLimit;
        std::array<char, presenceCountSize + presenceContactLimit * idSize> buffer;
        if (!read_exact(socket, std::span(buffer).first(presenceCountSize), deadline, stop)) return;
        const unsigned count = (static_cast<unsigned char>(buffer[0]) << 8) | static_cast<unsigned char>(buffer[1]);
        if (count > presenceContactLimit) return;
        const auto payload = std::span(buffer).first(presenceCountSize + count * idSize);
        Key mac{}, expected{};
        if (!read_exact(socket, payload.subspan(presenceCountSize), deadline, stop) ||
            !read_exact(socket, mac, deadline, stop) ||
            !presence_proof(connection->secret, 'L', connection->challenge, connection->raw, payload, expected) ||
            !matches(mac, expected)) return;

        auto watcher = std::make_shared<Presence>();
        watcher->connection = connection;
        const std::string device(connection->device());
        for (size_t i = 0; i < count; ++i) {
            const std::string_view id(payload.data() + presenceCountSize + i * idSize, idSize);
            if (!valid_id(id) || id == anyPeer || id == device ||
                !watcher->contacts.try_emplace(std::string(id)).second) return;
        }
        keep_presence_alive(socket);
#ifdef _WIN32
        struct SocketSignal {
            std::mutex& mutex;
            std::condition_variable_any& changed;
            bool ready{};
        } signal{mutex_, presenceChanged_};
        const std::unique_ptr<void, decltype(&WSACloseEvent)> readable(WSACreateEvent(), WSACloseEvent);
        bool eventDriven{};
        const auto closeWait = [&](PTP_WAIT wait) {
            SetThreadpoolWait(wait, nullptr, nullptr);
            WaitForThreadpoolWaitCallbacks(wait, TRUE);
            if (eventDriven) WSAEventSelect(socket, nullptr, 0);
            CloseThreadpoolWait(wait);
        };
        const std::unique_ptr<std::remove_pointer_t<PTP_WAIT>, decltype(closeWait)> socketWait(
            CreateThreadpoolWait([](PTP_CALLBACK_INSTANCE, void* context, PTP_WAIT, TP_WAIT_RESULT) {
                auto& pending = *static_cast<SocketSignal*>(context);
                {
                    std::lock_guard hold(pending.mutex);
                    pending.ready = true;
                }
                pending.changed.notify_all();
            }, &signal, nullptr), closeWait);
        eventDriven = readable && socketWait && WSAEventSelect(socket, readable.get(), FD_READ | FD_CLOSE) == 0;
        if (eventDriven) SetThreadpoolWait(socketWait.get(), readable.get(), nullptr);
#endif
        std::unique_lock lock(mutex_);
        if (!authorized(*connection) || (presences_.size() >= presenceLimit && !presences_.contains(device))) return;
        presences_.insert_or_assign(device, watcher);
        ++presenceRevision_;
        presenceChanged_.notify_all();

        const auto registered = [&] {
            const auto entry = presences_.find(device);
            return entry != presences_.end() && entry->second == watcher;
        };
        uint64_t sequence = 0, observed = 0;
        while (!stop.stop_requested() && registered()) {
            std::vector<PresenceNotice> notices;
            if (observed != presenceRevision_) {
                observed = presenceRevision_;
                for (auto& [id, last] : watcher->contacts) {
                    const auto peer = presences_.find(id);
                    const bool online = peer != presences_.end() && peer->second->contacts.contains(device);
                    if (last == online) continue;
                    last = online;
                    PresenceNotice notice{};
                    ++sequence;
                    for (size_t byte = 0; byte < presenceSequenceSize; ++byte)
                        notice[byte] = static_cast<char>(sequence >> (8 * (presenceSequenceSize - 1 - byte)));
                    notice[presenceSequenceSize] = online ? '+' : '-';
                    std::copy(id.begin(), id.end(), notice.begin() + presenceSequenceSize + 1);
                    notices.push_back(notice);
                }
            }
            lock.unlock();
            const auto socketIdle = [&] {
#ifdef _WIN32
                if (eventDriven) return true;
#endif
                char unsolicited{};
                return recv(socket, &unsolicited, 1, MSG_PEEK) < 0 && transient();
            };
            const bool alive = socketIdle() && std::ranges::all_of(notices, [&](const auto& notice) {
                const auto expiry = Clock::now() + handshakeLimit;
                return presence_proof(connection->secret, 'N', connection->challenge, connection->raw, notice, mac) &&
                       write_exact(socket, notice, expiry, stop) && write_exact(socket, mac, expiry, stop);
            });
            lock.lock();
            if (!alive) break;
#ifdef _WIN32
            if (eventDriven) {
                presenceChanged_.wait(lock, stop, [&] { return signal.ready || presenceRevision_ != observed; });
                if (signal.ready) break;
                continue;
            }
#endif
            // Platforms without a socket notification check for EOF on a bounded wait.
            presenceChanged_.wait_for(lock, stop, 250ms, [&] { return presenceRevision_ != observed; });
        }
        if (registered()) {
            presences_.erase(device);
            ++presenceRevision_;
            lock.unlock();
            presenceChanged_.notify_all();
        }
    }

    bool prune(std::vector<std::shared_ptr<Waiter>>& entries) {
        return std::erase_if(entries, [](const auto& waiter) {
            if (!waiter->registered) return false;
            char unsolicited{};
            const auto count = recv(waiter->connection->socket.value, &unsolicited, 1, MSG_PEEK);
            if (count < 0 && transient()) return false;
            waiter->claimed = true;
            return true;
        }) != 0;
    }

    void register_listener(std::shared_ptr<Connection> connection, std::stop_token stop) {
        const Route route{connection->request.service, std::string(connection->device())};
        auto listener = std::make_shared<Waiter>(connection);
        std::unique_lock lock(mutex_);
        if (!authorized(*connection)) return;
        auto& entries = routes_[route];
        if (prune(entries)) changed_.notify_all();
        if (entries.size() >= waitingLimit) {
            lock.unlock();
            connection->reply(Reply::busy, {}, stop);
            return;
        }
        entries.push_back(listener);
        lock.unlock();
        const bool acknowledged = connection->reply(Reply::waiting, {}, stop);
        lock.lock();
        if (acknowledged && !listener->invalidated) {
            listener->registered = true;
            changed_.notify_all();
            changed_.wait_for(lock, stop, waitLease, [&] { return listener->claimed || listener->invalidated; });
            if (listener->claimed) return;
        }
        auto found = routes_.find(route);
        if (found != routes_.end()) {
            std::erase(found->second, listener);
            if (found->second.empty()) routes_.erase(found);
        }
        lock.unlock();
        if (acknowledged && !stop.stop_requested()) connection->reply(Reply::expired, {}, stop);
    }

    void dial(std::shared_ptr<Connection> caller, std::stop_token stop) {
        std::shared_ptr<Waiter> listener;
        const Route requested{caller->request.service, std::string(caller->peer())};
        {
            std::unique_lock lock(mutex_);
            const auto claim = [&] {
                if (!authorized(*caller)) return true;
                const auto route = routes_.find(requested);
                if (route == routes_.end()) return false;
                auto& entries = route->second;
                if (prune(entries)) changed_.notify_all();
                if (entries.empty()) {
                    routes_.erase(route);
                    return false;
                }
                const auto allows = [&](std::string_view peer) {
                    // A device can reconnect on a new network before its previous socket notices the loss.
                    return std::ranges::find_if(entries.rbegin(), entries.rend(), [&](const auto& item) {
                        return item->registered && item->connection->peer() == peer;
                    });
                };
                auto found = allows(caller->device());
                if (found == entries.rend()) found = allows(anyPeer);
                if (found == entries.rend()) return false;
                listener = *found;
                entries.erase(std::prev(found.base()));
                if (entries.empty()) routes_.erase(route);
                listener->claimed = true;
                return true;
            };
            // The dial can arrive as the registration receipt is being delivered.
            changed_.wait_for(lock, stop, 250ms, claim);
        }
        if (!listener) {
            caller->reply(Reply::unavailable, {}, stop);
            return;
        }
        changed_.notify_all();
        const auto& receiver = *listener->connection;
        auto route = Reply::paired;
        if (supports_direct(caller->request) && supports_direct(receiver.request)) {
            const auto receiverEndpoint = observed_endpoint(receiver.socket.value);
            Key cookie{};
            const auto trial = [&](const DirectOffer& toReceiver, const DirectOffer& toCaller) -> std::optional<bool> {
                if (!receiver.send_offer(toReceiver, caller->device(), stop) ||
                    !caller->send_offer(toCaller, receiver.device(), stop)) return {};
                const auto deadline = Clock::now() + 3s;
                const auto callerReady = caller->receive_vote(toCaller, deadline, stop);
                const auto receiverReady = receiver.receive_vote(toReceiver, deadline, stop);
                if (!callerReady || !receiverReady) return {};
                return *callerReady && *receiverReady;
            };
            if (receiverEndpoint && random_bytes(cookie)) {
                const auto offer = direct_offer(receiverEndpoint->address, direct_port(receiver.request), cookie);
                const auto ready = trial(offer, offer);
                if (!ready) return;
                if (*ready) route = Reply::direct;
                else if (supports_simultaneous(caller->request) && supports_simultaneous(receiver.request)) {
                    const auto callerEndpoint = observed_endpoint(caller->socket.value);
                    if (callerEndpoint && receiverEndpoint->port >= minimumDirectPort &&
                        callerEndpoint->port >= minimumDirectPort && random_bytes(cookie)) {
                        const auto simultaneous = trial(direct_offer(callerEndpoint->address, callerEndpoint->port, cookie),
                            direct_offer(receiverEndpoint->address, receiverEndpoint->port, cookie));
                        if (!simultaneous) return;
                        if (*simultaneous) route = Reply::direct;
                    }
                }
            }
        }
        if (!receiver.reply(route, caller->device(), stop) ||
            !caller->reply(route, receiver.device(), stop) || route == Reply::direct) return;
        forward(caller->socket.value, receiver.socket.value, stop);
    }
};

struct Worker {
    std::shared_ptr<std::atomic_bool> done;
    std::jthread thread;
};

void watch_members(const std::filesystem::path& file, std::filesystem::file_time_type initialStamp,
                   Relay& relay, std::stop_token stop) {
    std::optional<std::filesystem::file_time_type> applied = initialStamp;
    std::optional<std::filesystem::file_time_type> rejected;
    const auto update = [&] {
        std::error_code error;
        const auto stamp = std::filesystem::last_write_time(file, error);
        if (error) {
            applied.reset();
            rejected.reset();
            return;
        }
        if (stamp == applied) return;
        try {
            relay.update_members(read_members(file));
            applied = stamp;
            rejected.reset();
        } catch (const std::exception& failure) {
            if (stamp != rejected) {
                std::cerr << "Member file not applied: " << failure.what() << '\n';
                rejected = stamp;
            }
        }
    };
#ifdef _WIN32
    const auto directory = file.parent_path().empty() ? std::filesystem::path(L".") : file.parent_path();
    const auto notification = FindFirstChangeNotificationW(directory.c_str(), FALSE,
        FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE);
    if (notification != INVALID_HANDLE_VALUE) {
        const std::unique_ptr<void, decltype(&FindCloseChangeNotification)> changed(notification, FindCloseChangeNotification);
        const fw3::transfer::StopEvent cancelled(stop);
        if (cancelled) {
            const HANDLE events[]{cancelled.get(), changed.get()};
            update();
            while (WaitForMultipleObjects(2, events, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
                if (!FindNextChangeNotification(changed.get())) break;
                update();
            }
            if (stop.stop_requested()) return;
        }
    }
#endif
    std::condition_variable_any changed;
    std::mutex mutex;
    std::unique_lock lock(mutex);
    while (!stop.stop_requested()) {
        changed.wait_for(lock, stop, 1s, [] { return false; });
        if (!stop.stop_requested()) update();
    }
}

} // namespace

void fw3::relay::serve(const char* address, const char* port, const std::filesystem::path& file,
                       std::stop_token stop, const std::function<void()>& ready) {
    [[maybe_unused]] const Network network;
    const auto initialStamp = std::filesystem::last_write_time(file);
    Relay relay(read_members(file));
    const auto listener = bind_listener(address, port);
#ifdef _WIN32
    const fw3::transfer::StopEvent cancelled(stop);
    const std::unique_ptr<void, decltype(&WSACloseEvent)> incoming(WSACreateEvent(), WSACloseEvent);
    const std::unique_ptr<void, decltype(&CloseHandle)> finished(CreateEventW(nullptr, FALSE, FALSE, nullptr), CloseHandle);
    const bool eventDriven = stop.stop_possible() && cancelled && incoming && finished &&
                             WSAEventSelect(listener.value, incoming.get(), FD_ACCEPT) == 0;
    const HANDLE events[]{cancelled.get(), finished.get(), incoming.get()};
#endif
    std::jthread membership([&](std::stop_token stop) { watch_members(file, initialStamp, relay, stop); });
    std::vector<Worker> workers;
    workers.reserve(workerLimit);
    if (ready) ready();
    while (!quitting && !stop.stop_requested()) {
        std::erase_if(workers, [](const Worker& worker) { return worker.done->load(); });
#ifdef _WIN32
        if (eventDriven) {
            const auto event = WaitForMultipleObjects(3, events, FALSE, INFINITE);
            if (event == WAIT_OBJECT_0 + 1) continue;
            if (event == WAIT_OBJECT_0) break;
            WSANETWORKEVENTS acceptedEvents{};
            if (event != WAIT_OBJECT_0 + 2 || WSAEnumNetworkEvents(listener.value, incoming.get(), &acceptedEvents))
                throw std::runtime_error("Could not wait for relay connections");
        } else
#endif
        if (!wait_socket(listener.value, POLLIN, Clock::now() + 100ms, stop)) continue;
        Socket client(accept(listener.value, nullptr, nullptr));
        if (!client || workers.size() >= workerLimit) continue;
#ifdef _WIN32
        if (eventDriven && WSAEventSelect(client.value, nullptr, 0)) continue;
#endif
        if (!nonblocking(client.value)) continue;
        auto done = std::make_shared<std::atomic_bool>();
        workers.push_back({done, std::jthread([&, done, client = std::move(client)](std::stop_token stop) mutable {
            try { relay.handle(std::move(client), stop); } catch (const std::exception&) {}
            done->store(true);
#ifdef _WIN32
            if (eventDriven) SetEvent(finished.get());
#endif
        })});
    }
    for (auto& worker : workers) worker.thread.request_stop();
}

#ifndef FW3_RELAY_EMBEDDED
namespace {
void print_key() {
    Key value{};
    if (!random_bytes(value)) throw std::runtime_error("Unable to generate a relay key");
    constexpr std::string_view digits = "0123456789abcdef";
    for (unsigned char byte : value) std::cout << digits[byte >> 4] << digits[byte & 15];
    std::cout << '\n';
}

void help(std::ostream& output) {
    output << "fw3relay serve <bind-address> <port> <members-file>\n"
              "fw3relay keygen\n"
              "fw3relay check-members <members-file>\n"
              "Each members-file row contains a device fingerprint and its unique relay key.\n";
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--help") { help(std::cout); return 0; }
        if (argc == 2 && std::string_view(argv[1]) == "keygen") { print_key(); return 0; }
        if (argc == 3 && std::string_view(argv[1]) == "check-members") {
            std::cout << "members\t" << read_members(argv[2]).size() << '\n';
            return 0;
        }
        if (argc == 5 && std::string_view(argv[1]) == "serve") {
            std::signal(SIGINT, interrupt);
            std::signal(SIGTERM, interrupt);
            fw3::relay::serve(argv[2], argv[3], argv[4], {},
                [&] { std::cout << "listening\t" << argv[2] << '\t' << argv[3] << std::endl; });
            return 0;
        }
        help(std::cerr);
        return 2;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
#endif
