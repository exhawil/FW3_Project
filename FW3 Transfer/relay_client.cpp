#include "relay_client.hpp"
#include "relay_websocket.hpp"
#include "transfer.hpp"
#include "wait_stop.hpp"

#include <windows.h>
#include <mstcpip.h>
#include <wincrypt.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <cstdint>
#include <fstream>
#include <list>
#include <memory>
#include <mutex>
#include <vector>
#include <utility>
#include <thread>

namespace fw3::transfer::tunnel {
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
using namespace relay;

constexpr std::string_view settingsVersion = "FW3-RELAY1";
constexpr auto settingsFile = L"relay.cfg";
constexpr auto hostedSettingsFile = L"managed-relay.cfg";

[[noreturn]] void fail(const wchar_t* message) { throw Error{message}; }

bool valid_host(std::wstring_view host) {
    return !host.empty() && host.size() <= 253 && std::ranges::all_of(host, [](wchar_t ch) {
        return (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') ||
               (ch >= L'0' && ch <= L'9') || ch == L'-' || ch == L'.' || ch == L':';
    });
}
bool valid_port(unsigned value) { return value > 0 && value <= 65535; }

bool ready(SOCKET socket, bool writing, Clock::time_point expires, std::stop_token stop) {
    while (!stop.stop_requested()) {
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(expires - Clock::now());
        if (remaining <= 0ms) return false;
        timeval timeout{0, static_cast<long>(std::min(remaining, 100ms).count() * 1000)};
        fd_set sockets{}, errors{};
        FD_SET(socket, &sockets);
        FD_SET(socket, &errors);
        const auto count = select(0, writing ? nullptr : &sockets, writing ? &sockets : nullptr, &errors, &timeout);
        if (count != 0) return count > 0;
    }
    return false;
}

bool wait_for_registration_reply(SOCKET socket, Clock::time_point expires, std::stop_token stop) {
    const StopEvent cancelled(stop);
    const std::unique_ptr<void, decltype(&WSACloseEvent)> readable(WSACreateEvent(), WSACloseEvent);
    if (!cancelled || !readable || WSAEventSelect(socket, readable.get(), FD_READ | FD_CLOSE))
        return ready(socket, false, expires, stop);
    const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(expires - Clock::now());
    const auto timeout = static_cast<DWORD>(std::clamp(remaining.count(), 0LL, static_cast<long long>(INFINITE - 1)));
    const HANDLE events[]{cancelled.get(), readable.get()};
    const auto event = WaitForMultipleObjects(2, events, FALSE, timeout);
    WSAEventSelect(socket, nullptr, 0);
    return event == WAIT_OBJECT_0 + 1 && !stop.stop_requested();
}

bool exchange(SOCKET socket, std::span<char> bytes, std::span<const char> output,
              Clock::time_point expires, std::stop_token stop) {
    while ((!bytes.empty() || !output.empty()) && !stop.stop_requested() && Clock::now() < expires) {
        const bool writing = !output.empty();
        const auto count = writing ? ::send(socket, output.data(), static_cast<int>(output.size()), 0)
                                   : recv(socket, bytes.data(), static_cast<int>(bytes.size()), 0);
        if (count > 0) {
            if (writing) output = output.subspan(static_cast<size_t>(count));
            else bytes = bytes.subspan(static_cast<size_t>(count));
        } else if (count == 0 || WSAGetLastError() != WSAEWOULDBLOCK ||
                   !ready(socket, writing, expires, stop)) {
            return false;
        }
    }
    return bytes.empty() && output.empty();
}

bool set_nonblocking(SOCKET socket) noexcept {
    u_long enabled = 1;
    return ioctlsocket(socket, FIONBIO, &enabled) == 0;
}

bool allow_port_reuse(SOCKET socket) noexcept {
    const BOOL enabled = TRUE;
    return setsockopt(socket, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&enabled), sizeof(enabled)) == 0;
}

bool reuses_port(SOCKET socket) noexcept {
    BOOL enabled{};
    int size = sizeof(enabled);
    return getsockopt(socket, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<char*>(&enabled), &size) == 0 && enabled;
}

void set_nodelay(SOCKET socket) noexcept {
    const BOOL enabled = TRUE;
    setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&enabled), sizeof(enabled));
}

bool connect_succeeded(SOCKET socket) noexcept {
    int error{}, bytes = sizeof(error);
    return getsockopt(socket, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &bytes) == 0 && !error;
}

bool connect_to(SOCKET socket, const sockaddr* address, int length, Clock::time_point deadline, std::stop_token stop) {
    if (connect(socket, address, length) == 0) return true;
    return WSAGetLastError() == WSAEWOULDBLOCK && ready(socket, true, deadline, stop) && connect_succeeded(socket);
}

Connection listen_direct(SOCKET lobby) {
    sockaddr_storage local{};
    int length = sizeof(local);
    if (getsockname(lobby, reinterpret_cast<sockaddr*>(&local), &length) != 0 ||
        (local.ss_family != AF_INET && local.ss_family != AF_INET6)) return {};
    if (local.ss_family == AF_INET) reinterpret_cast<sockaddr_in*>(&local)->sin_port = 0;
    else reinterpret_cast<sockaddr_in6*>(&local)->sin6_port = 0;
    Connection listener;
    listener.socket = socket(local.ss_family, SOCK_STREAM, IPPROTO_TCP);
    if (listener.socket == INVALID_SOCKET) return {};
    const BOOL exclusive = TRUE;
    if (setsockopt(listener.socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive),
                   sizeof(exclusive)) != 0 || !set_nonblocking(listener.socket) ||
        bind(listener.socket, reinterpret_cast<const sockaddr*>(&local), length) != 0 ||
        ::listen(listener.socket, 4) != 0) return {};
    return listener;
}

unsigned listener_port(SOCKET listener) noexcept {
    sockaddr_storage local{};
    int length = sizeof(local);
    if (listener == INVALID_SOCKET || getsockname(listener, reinterpret_cast<sockaddr*>(&local), &length) != 0)
        return 0;
    return ntohs(local.ss_family == AF_INET ? reinterpret_cast<const sockaddr_in*>(&local)->sin_port :
                                             reinterpret_cast<const sockaddr_in6*>(&local)->sin6_port);
}

bool relay_is_loopback(SOCKET relaySocket) noexcept {
    sockaddr_storage address{};
    int length = sizeof(address);
    if (getpeername(relaySocket, reinterpret_cast<sockaddr*>(&address), &length) != 0) return false;
    if (address.ss_family == AF_INET)
        return (ntohl(reinterpret_cast<const sockaddr_in*>(&address)->sin_addr.s_addr) >> 24) == 127;
    if (address.ss_family != AF_INET6) return false;
    const auto& ipv6 = reinterpret_cast<const sockaddr_in6*>(&address)->sin6_addr;
    return IN6_IS_ADDR_LOOPBACK(&ipv6) || (IN6_IS_ADDR_V4MAPPED(&ipv6) && ipv6.u.Byte[12] == 127);
}

Connection try_direct(const DirectOffer& offer, Role role, SOCKET listener, SOCKET relaySocket,
                      bool simultaneous, std::stop_token stop) {
    Connection connection;
    const auto deadline = Clock::now() + (simultaneous ? 1600ms : 700ms);
    Key dialTag{}, waitTag{}, received{};
    const auto cookie = direct_cookie(offer);
    if (!direct_hello(cookie, Role::dial, dialTag) || !direct_hello(cookie, Role::wait, waitTag)) return {};
    if (role == Role::wait && !simultaneous) {
        while (ready(listener, false, deadline, stop)) {
            Connection accepted;
            accepted.socket = accept(listener, nullptr, nullptr);
            if (accepted.socket == INVALID_SOCKET) break;
            if (!set_nonblocking(accepted.socket)) continue;
            set_nodelay(accepted.socket);
            const auto greetingLimit = std::min(deadline, Clock::now() + 250ms);
            if (exchange(accepted.socket, received, {}, greetingLimit, stop) && matches(received, dialTag) &&
                exchange(accepted.socket, {}, waitTag, greetingLimit, stop)) return accepted;
        }
        return {};
    }
    constexpr std::array<char, 12> mappedPrefix{0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                                static_cast<char>(255), static_cast<char>(255)};
    if (direct_port(offer) < minimumDirectPort) return {};
    const bool ipv4 = std::equal(mappedPrefix.begin(), mappedPrefix.end(), offer.begin());
    sockaddr_storage remote{};
    int length{};
    if (ipv4) {
        auto& address = *reinterpret_cast<sockaddr_in*>(&remote);
        address.sin_family = AF_INET;
        address.sin_port = htons(static_cast<unsigned short>(direct_port(offer)));
        std::memcpy(&address.sin_addr, offer.data() + mappedPrefix.size(), sizeof(address.sin_addr));
        const auto numeric = ntohl(address.sin_addr.s_addr);
        if (!numeric || numeric >= 0xe0000000UL || ((numeric >> 24) == 127 && !relay_is_loopback(relaySocket)))
            return {};
        length = sizeof(address);
    } else {
        auto& address = *reinterpret_cast<sockaddr_in6*>(&remote);
        address.sin6_family = AF_INET6;
        address.sin6_port = htons(static_cast<unsigned short>(direct_port(offer)));
        std::memcpy(&address.sin6_addr, offer.data(), sizeof(address.sin6_addr));
        if (IN6_IS_ADDR_UNSPECIFIED(&address.sin6_addr) || IN6_IS_ADDR_MULTICAST(&address.sin6_addr) ||
            IN6_IS_ADDR_LINKLOCAL(&address.sin6_addr) ||
            (IN6_IS_ADDR_LOOPBACK(&address.sin6_addr) && !relay_is_loopback(relaySocket))) return {};
        length = sizeof(address);
    }
    connection.socket = socket(remote.ss_family, SOCK_STREAM, IPPROTO_TCP);
    if (connection.socket == INVALID_SOCKET || !set_nonblocking(connection.socket)) return {};
    set_nodelay(connection.socket);
    if (simultaneous) {
        sockaddr_storage local{};
        int localLength = sizeof(local);
        if (!allow_port_reuse(connection.socket) ||
            getsockname(relaySocket, reinterpret_cast<sockaddr*>(&local), &localLength) != 0 ||
            local.ss_family != remote.ss_family ||
            bind(connection.socket, reinterpret_cast<const sockaddr*>(&local), localLength) != 0) return {};
    }
    if (!connect_to(connection.socket, reinterpret_cast<const sockaddr*>(&remote), length, deadline, stop)) return {};
    if (role == Role::dial) {
        if (!exchange(connection.socket, {}, dialTag, deadline, stop) ||
            !exchange(connection.socket, received, {}, deadline, stop) || !matches(received, waitTag)) return {};
    } else if (!exchange(connection.socket, received, {}, deadline, stop) || !matches(received, dialTag) ||
               !exchange(connection.socket, {}, waitTag, deadline, stop)) return {};
    return connection;
}

struct ProbeFailures {
    std::mutex mutex;
    std::vector<std::pair<std::string, Clock::time_point>> recent;

    bool allowed(std::string_view peer) {
        const std::lock_guard lock(mutex);
        const auto now = Clock::now();
        std::erase_if(recent, [&](const auto& entry) { return entry.second <= now; });
        return std::ranges::none_of(recent, [&](const auto& entry) { return entry.first == peer; });
    }

    void remember(std::string_view peer) {
        const std::lock_guard lock(mutex);
        if (std::ranges::any_of(recent, [&](const auto& entry) { return entry.first == peer; })) return;
        if (recent.size() == 64) recent.erase(recent.begin());
        recent.emplace_back(peer, Clock::now() + 30s);
    }
};
ProbeFailures failedProbes;

using ResolvedAddresses = std::unique_ptr<ADDRINFOEXW, decltype(&FreeAddrInfoExW)>;

class RelayAddressPreference {
public:
    int family(const Settings& settings) {
        const std::lock_guard lock(mutex_);
        const auto entry = find(settings);
        return entry != recent_.end() && Clock::now() - entry->used < 5min ? entry->family : AF_UNSPEC;
    }

    void remember(const Settings& settings, int family) {
        const std::lock_guard lock(mutex_);
        auto entry = find(settings);
        if (entry != recent_.end()) {
            entry->family = family;
            entry->used = Clock::now();
            recent_.splice(recent_.begin(), recent_, entry);
        } else {
            recent_.push_front({settings.host, settings.port, family, Clock::now()});
            if (recent_.size() > 8) recent_.pop_back();
        }
    }

private:
    struct Entry {
        std::wstring host;
        unsigned port;
        int family;
        Clock::time_point used;
    };
    std::list<Entry>::iterator find(const Settings& settings) {
        return std::ranges::find_if(recent_, [&](const auto& entry) {
            return entry.port == settings.port && entry.host == settings.host;
        });
    }

    std::mutex mutex_;
    std::list<Entry> recent_;
};

RelayAddressPreference relayAddresses;

ResolvedAddresses resolve_relay(const Settings& settings, std::stop_token stop) {
    if (stop.stop_requested()) fail(L"중계 연결을 취소했습니다.");
    const StopEvent cancelled(stop);
    const std::unique_ptr<void, decltype(&CloseHandle)> completed(CreateEventW(nullptr, TRUE, FALSE, nullptr), CloseHandle);
    if (!cancelled || !completed) throw Error{L"중계 서버 주소 조회 이벤트를 만들 수 없습니다.", true};

    ADDRINFOEXW hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    hints.ai_flags = AI_NUMERICSERV;
    ADDRINFOEXW* raw{};
    OVERLAPPED query{};
    query.hEvent = completed.get();
    HANDLE operation{};
    const auto servicePort = std::to_wstring(settings.port);
    auto status = GetAddrInfoExW(settings.host.c_str(), servicePort.c_str(), NS_DNS, nullptr, &hints,
                                 &raw, nullptr, &query, nullptr, &operation);
    DWORD wait = WAIT_OBJECT_0 + 1;
    if (status == WSA_IO_PENDING) {
        const HANDLE signals[]{cancelled.get(), completed.get()};
        wait = WaitForMultipleObjects(2, signals, FALSE, 5000);
        if (wait != WAIT_OBJECT_0 + 1) {
            GetAddrInfoExCancel(&operation);
            // The provider may still write to query and raw if completion won the race.
            WaitForSingleObject(completed.get(), INFINITE);
        }
        status = GetAddrInfoExOverlappedResult(&query);
    }
    ResolvedAddresses resolved(raw, FreeAddrInfoExW);
    if (stop.stop_requested()) fail(L"중계 연결을 취소했습니다.");
    if (wait == WAIT_TIMEOUT) throw Error{L"중계 서버 주소 조회 시간이 초과되었습니다.", true};
    if (wait != WAIT_OBJECT_0 + 1 || status != 0 || !resolved)
        throw Error{L"중계 서버 주소를 찾을 수 없습니다.", true};
    return resolved;
}

Connection dial(const Settings& settings, std::stop_token stop) {
    if (settings.host.starts_with(web_relay::endpointPrefix)) {
        if (stop.stop_requested()) fail(L"중계 연결을 취소했습니다.");
        Connection connection;
        connection.socket = web_relay::connect(std::wstring_view(settings.host).substr(web_relay::endpointPrefix.size()), stop);
        if (!set_nonblocking(connection.socket)) fail(L"터널 연결을 준비할 수 없습니다.");
        return connection;
    }
    const auto resolved = resolve_relay(settings, stop);
    std::vector<const ADDRINFOEXW*> addresses;
    for (auto* entry = resolved.get(); entry; entry = entry->ai_next) addresses.push_back(entry);
    if (addresses.size() > 1) {
        const auto family = relayAddresses.family(settings);
        const auto preferred = std::ranges::find_if(addresses, [&](const auto* entry) { return entry->ai_family == family; });
        if (preferred != addresses.end()) std::rotate(addresses.begin(), preferred, preferred + 1);
        const auto alternate = std::find_if(addresses.begin() + 1, addresses.end(), [&](const auto* entry) {
            return entry->ai_family != addresses.front()->ai_family;
        });
        if (alternate != addresses.end()) std::rotate(addresses.begin() + 1, alternate, alternate + 1);
    }

    const auto deadline = Clock::now() + 5s;
    const StopEvent cancelled(stop);
    const std::unique_ptr<void, decltype(&WSACloseEvent)> connected(WSACreateEvent(), WSACloseEvent);
    if (!cancelled || !connected) throw Error{L"중계 연결 이벤트를 만들 수 없습니다.", true};
    const HANDLE signals[]{cancelled.get(), connected.get()};
    auto nextAttempt = Clock::now();
    auto next = addresses.begin();
    struct PendingDial { Connection connection; int family; };
    std::list<PendingDial> pending;
    while (!stop.stop_requested() && Clock::now() < deadline) {
        const bool canStart = next != addresses.end() && pending.size() < FD_SETSIZE;
        if (canStart && (pending.empty() || Clock::now() >= nextAttempt)) {
            const auto* entry = *next++;
            Connection connection;
            connection.socket = socket(entry->ai_family, entry->ai_socktype, entry->ai_protocol);
            if (connection.socket == INVALID_SOCKET || WSAEventSelect(connection.socket, connected.get(), FD_CONNECT))
                continue;
            (void)allow_port_reuse(connection.socket);
            set_nodelay(connection.socket);
            nextAttempt = Clock::now() + 250ms;
            if (connect(connection.socket, entry->ai_addr, static_cast<int>(entry->ai_addrlen)) == 0) {
                if (!stop.stop_requested() && !WSAEventSelect(connection.socket, nullptr, 0)) {
                    relayAddresses.remember(settings, entry->ai_family);
                    return connection;
                }
                continue;
            }
            if (WSAGetLastError() == WSAEWOULDBLOCK) pending.push_back({std::move(connection), entry->ai_family});
            continue;
        }
        if (pending.empty()) break;

        const auto until = canStart ? std::min(deadline, nextAttempt) : deadline;
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(until - Clock::now());
        if (remaining <= 0ms) continue;
        const auto wait = WaitForMultipleObjects(2, signals, FALSE, static_cast<DWORD>(remaining.count()));
        if (wait == WAIT_TIMEOUT) continue;
        if (wait != WAIT_OBJECT_0 + 1 || stop.stop_requested()) break;
        // Clear the shared event once, before reading each socket's independent FD_CONNECT record.
        if (!WSAResetEvent(connected.get())) break;
        for (auto attempt = pending.begin(); attempt != pending.end();) {
            WSANETWORKEVENTS events{};
            if (WSAEnumNetworkEvents(attempt->connection.socket, nullptr, &events)) {
                attempt = pending.erase(attempt);
                continue;
            }
            if (!(events.lNetworkEvents & FD_CONNECT)) { ++attempt; continue; }
            if (!events.iErrorCode[FD_CONNECT_BIT] && !stop.stop_requested() &&
                !WSAEventSelect(attempt->connection.socket, nullptr, 0)) {
                relayAddresses.remember(settings, attempt->family);
                return std::move(attempt->connection);
            }
            attempt = pending.erase(attempt);
        }
    }
    if (stop.stop_requested()) fail(L"중계 연결을 취소했습니다.");
    throw Error{L"중계 서버에 연결할 수 없습니다.", true};
}

void verify_settings(const Settings& settings) {
    if (!valid_endpoint(settings.host, settings.port) ||
        std::ranges::all_of(settings.key, [](char byte) { return byte == 0; }))
        fail(L"중계 주소, 포트 또는 기기별 중계 키가 올바르지 않습니다.");
}
} // namespace

bool valid_endpoint(std::wstring_view host, unsigned endpointPort) noexcept {
    if (host.starts_with(web_relay::endpointPrefix))
        return endpointPort == 443 && web_relay::valid_host(host.substr(web_relay::endpointPrefix.size()));
    return valid_host(host) && valid_port(endpointPort);
}

Connection::Connection(Connection&& other) noexcept
    : socket(other.release()), peer(std::move(other.peer)), status(other.status), direct(other.direct) {}
Connection::~Connection() { if (socket != INVALID_SOCKET) closesocket(socket); }
SOCKET Connection::release() noexcept { return std::exchange(socket, INVALID_SOCKET); }

namespace {
std::optional<Settings> read_route(const std::filesystem::path& path) {
    const auto handle = CreateFileW(path.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return {};
        fail(L"중계 설정을 읽을 수 없습니다.");
    }
    std::unique_ptr<void, decltype(&CloseHandle)> input(handle, CloseHandle);
    std::array<char, 4096 + 300> buffer{};
    DWORD size{};
    if (!ReadFile(input.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &size, nullptr) ||
        size == buffer.size()) fail(L"중계 설정을 읽을 수 없습니다.");
    input.reset();

    std::string_view fields(buffer.data(), size);
    const auto line = [&] {
        const auto end = fields.find('\n');
        if (end == fields.npos) fail(L"중계 설정 형식이 올바르지 않습니다.");
        const auto value = fields.substr(0, end);
        fields.remove_prefix(end + 1);
        return value;
    };
    if (line() != settingsVersion) fail(L"중계 설정 형식이 올바르지 않습니다.");
    const auto host = line();
    if (host.size() > 253) fail(L"중계 서버 주소가 너무 깁니다.");
    Settings settings{wide(host)};
    const auto portText = line();
    const auto parsed = std::from_chars(portText.data(), portText.data() + portText.size(), settings.port);
    if (parsed.ec != std::errc{} || parsed.ptr != portText.data() + portText.size())
        fail(L"중계 포트가 올바르지 않습니다.");
    if (fields.empty() || fields.size() >= 4096) fail(L"저장된 중계 키가 올바르지 않습니다.");
    const auto offset = static_cast<std::size_t>(fields.data() - buffer.data());
    DATA_BLOB encoded{static_cast<DWORD>(fields.size()), reinterpret_cast<BYTE*>(buffer.data() + offset)}, decoded{};
    if (!CryptUnprotectData(&encoded, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &decoded))
        fail(L"이 Windows 사용자에서 중계 키를 읽을 수 없습니다.");
    const std::unique_ptr<void, decltype(&LocalFree)> owned(decoded.pbData, LocalFree);
    if (decoded.cbData != settings.key.size()) fail(L"저장된 중계 키 길이가 올바르지 않습니다.");
    std::memcpy(settings.key.data(), decoded.pbData, settings.key.size());
    SecureZeroMemory(decoded.pbData, decoded.cbData);
    verify_settings(settings);
    return settings;
}

void save_route(const std::filesystem::path& path, const Settings& settings) {
    verify_settings(settings);
    std::filesystem::create_directories(path.parent_path());
    auto copy = settings.key;
    DATA_BLOB clear{static_cast<DWORD>(copy.size()), reinterpret_cast<BYTE*>(copy.data())}, encoded{};
    const auto protectedKey = CryptProtectData(&clear, L"FW3 Transfer relay", nullptr, nullptr, nullptr,
                                                CRYPTPROTECT_UI_FORBIDDEN, &encoded);
    SecureZeroMemory(copy.data(), copy.size());
    if (!protectedKey) fail(L"중계 키를 Windows 사용자 계정에 저장할 수 없습니다.");
    const std::unique_ptr<void, decltype(&LocalFree)> owned(encoded.pbData, LocalFree);
    auto contents = std::string(settingsVersion) + '\n' + utf8(settings.host) + '\n' +
                    std::to_string(settings.port) + '\n';
    contents.append(reinterpret_cast<const char*>(encoded.pbData), encoded.cbData);
    write_durable_setting(path, contents, true);
}

void clear_route(const std::filesystem::path& path) {
    std::error_code error;
    std::filesystem::remove(path, error);
    if (error) fail(L"저장한 중계 설정을 지울 수 없습니다.");
}
} // namespace

std::optional<Settings> read_client_settings(const std::filesystem::path& directory) {
    return read_route(directory / settingsFile);
}

std::optional<Settings> read_settings(const std::filesystem::path& directory) {
    if (std::ifstream(directory / L"managed-relay-enabled").get() == '1') {
        if (auto hosted = read_route(directory / hostedSettingsFile)) return hosted;
    }
    return read_client_settings(directory);
}

void save_settings(const std::filesystem::path& directory, const Settings& settings) {
    save_route(directory / settingsFile, settings);
}

void save_hosted_settings(const std::filesystem::path& directory, const Settings& settings) {
    save_route(directory / hostedSettingsFile, settings);
}

void clear_hosted_settings(const std::filesystem::path& directory) {
    clear_route(directory / hostedSettingsFile);
}

void clear_settings(const std::filesystem::path& directory) {
    clear_route(directory / settingsFile);
}

Connection open(const Settings& settings, std::string_view identity, Role role, Service service,
                std::string_view peer, std::stop_token stop, std::chrono::milliseconds wait) {
    Request request{role, service};
    if (!valid_id(identity) || !valid_id(peer)) fail(L"중계 연결에 필요한 기기 키가 올바르지 않습니다.");
    std::ranges::copy(identity, request.device.begin());
    std::ranges::copy(peer, request.peer.begin());
    if (!random_bytes(request.nonce)) fail(L"중계 인증 난수를 생성할 수 없습니다.");
    auto connection = dial(settings, stop);
    const bool directCapable = !settings.host.starts_with(web_relay::endpointPrefix);
    auto listener = directCapable && role == Role::wait ? listen_direct(connection.socket) : Connection{};
    const auto candidatePort = listener_port(listener.socket);
    if (directCapable && ((role == Role::wait && candidatePort >= minimumDirectPort) ||
                         (role == Role::dial && failedProbes.allowed(peer))))
        offer_direct(request, candidatePort, reuses_port(connection.socket));
    const auto body = encode(request);
    const auto deadline = Clock::now() + 5s;
    Key challenge{}, clientMac{};
    if (!exchange(connection.socket, challenge, {}, deadline, stop))
        throw Error{L"중계 서버와 인증 정보를 교환하기 전에 연결이 끊겼습니다.", false, true};
    if (!proof(settings.key, 'C', challenge, body, {}, clientMac))
        fail(L"중계 연결의 인증 정보를 생성할 수 없습니다.");
    if (!exchange(connection.socket, {}, body, deadline, stop) ||
        !exchange(connection.socket, {}, clientMac, deadline, stop))
        throw Error{L"중계 서버와 인증 정보를 교환하는 중 연결이 끊겼습니다.", false, true};

    const auto read_reply = [&](Clock::time_point expires) {
        ReplyBytes payload{};
        Key serverMac{}, expected{};
        if (!exchange(connection.socket, payload, {}, expires, stop) ||
            !exchange(connection.socket, serverMac, {}, expires, stop))
            throw Error{L"중계 서버의 응답을 받기 전에 연결이 끊겼습니다.", false, true};
        if (!proof(settings.key, 'S', challenge, body, payload, expected) ||
            !matches(expected, serverMac)) fail(L"중계 서버의 응답을 인증할 수 없습니다.");
        const auto status = static_cast<Reply>(payload.front());
        const std::string_view other(payload.data() + 1, idSize);
        const bool paired = status == Reply::paired || status == Reply::trial || status == Reply::direct;
        if (!valid_id(other) || (paired ? other == anyPeer || other == identity : other != anyPeer) ||
            (paired && peer != anyPeer && other != peer))
            fail(L"중계 서버의 응답에 올바르지 않은 기기가 포함되어 있습니다.");
        connection.peer.assign(other);
        return status;
    };
    auto status = read_reply(deadline);
    if (role == Role::wait && status == Reply::waiting) {
        const auto expires = Clock::now() + wait;
        if (!wait_for_registration_reply(connection.socket, expires, stop))
            throw Error{L"중계 서버의 응답을 받기 전에 연결이 끊겼습니다.", false, true};
        status = read_reply(expires);
    }
    for (unsigned attempt = 0; status == Reply::trial && supports_direct(request) &&
                              attempt < (supports_simultaneous(request) ? 2u : 1u); ++attempt) {
        const auto expires = Clock::now() + 4s;
        DirectOffer offer{};
        Key tag{}, expected{};
        if (!exchange(connection.socket, offer, {}, expires, stop) ||
            !exchange(connection.socket, tag, {}, expires, stop) ||
            !proof(settings.key, 'O', challenge, body, offer, expected) || !matches(expected, tag))
            fail(L"직접 연결 정보를 인증할 수 없습니다.");
        auto direct = try_direct(offer, role, listener.socket, connection.socket, attempt != 0, stop);
        const auto vote = direct_vote(direct.socket != INVALID_SOCKET, offer);
        if (!proof(settings.key, 'V', challenge, body, vote, tag) ||
            !exchange(connection.socket, {}, vote, expires, stop) ||
            !exchange(connection.socket, {}, tag, expires, stop))
            fail(L"직접 연결 결과를 중계 서버에 보낼 수 없습니다.");
        const auto matchedPeer = connection.peer;
        status = read_reply(expires);
        if (connection.peer != matchedPeer ||
            (status != Reply::paired && status != Reply::direct && status != Reply::trial))
            fail(L"중계 서버의 직접 연결 결과가 올바르지 않습니다.");
        if (status == Reply::direct) {
            if (direct.socket == INVALID_SOCKET) fail(L"직접 연결 소켓이 없습니다.");
            closesocket(connection.release());
            connection.socket = direct.release();
            connection.direct = true;
            status = Reply::paired;
        } else if (status == Reply::paired && role == Role::dial) failedProbes.remember(peer);
    }
    if (status == Reply::unavailable || status == Reply::expired || status == Reply::busy) {
        closesocket(connection.release());
    } else if (status != Reply::paired) {
        fail(L"지원하지 않는 중계 서버 상태입니다.");
    }
    connection.status = status;
    return connection;
}

void listen(const std::filesystem::path& directory, std::string_view identity, relay::Service service,
            std::stop_token stop, const Accepted& accepted) {
    const auto configured = [&] {
        try { return read_settings(directory); }
        catch (const Error&) { return std::optional<Settings>{}; }
    };
    const auto registerWithRelay = [&](std::stop_token registration, const Settings& settings) {
        std::mutex mutex;
        std::condition_variable_any retry;
        while (!registration.stop_requested()) {
            try {
                auto route = open(settings, identity, relay::Role::wait, service, relay::anyPeer, registration);
                if (route.status == relay::Reply::paired && !registration.stop_requested()) {
                    accepted(route, settings);
                    continue;
                }
                if (route.status == relay::Reply::expired) continue;
            } catch (const Error&) {
                // Keep LAN reception available while the relay is unreachable or reconfigured.
            }
            std::unique_lock lock(mutex);
            retry.wait_for(lock, registration, 1s, [] { return false; });
        }
    };

    const auto change = FindFirstChangeNotificationW(directory.c_str(), FALSE,
        FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE);
    if (change == INVALID_HANDLE_VALUE) {
        if (const auto settings = configured()) registerWithRelay(stop, *settings);
        return;
    }
    const std::unique_ptr<void, decltype(&FindCloseChangeNotification)> changes(change, FindCloseChangeNotification);
    const std::unique_ptr<void, decltype(&CloseHandle)> wake(CreateEventW(nullptr, TRUE, FALSE, nullptr), CloseHandle);
    if (!wake) {
        if (const auto settings = configured()) registerWithRelay(stop, *settings);
        return;
    }
    std::stop_callback wakeOnStop(stop, [&] { SetEvent(wake.get()); });
    std::jthread waiting;
    std::optional<Settings> current;
    const HANDLE events[]{wake.get(), changes.get()};
    while (!stop.stop_requested()) {
        if (auto next = configured(); current != next) {
            waiting.request_stop();
            if (waiting.joinable()) waiting.join();
            if (stop.stop_requested()) break;
            // A running transfer can outlast more than one settings change.
            current = configured();
            if (current) waiting = std::jthread(registerWithRelay, *current);
        }
        if (WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0 + 1 ||
            !FindNextChangeNotification(changes.get())) break;
    }
}

void watch_presence(const Settings& settings, std::string_view identity, const std::vector<std::string>& contacts,
                    std::stop_token stop, const PresenceChanged& changed) {
    Request request{Role::wait, Service::presence};
    if (!valid_id(identity) || contacts.empty() || contacts.size() > presenceContactLimit ||
        !random_bytes(request.nonce)) return;
    std::ranges::copy(identity, request.device.begin());
    std::ranges::copy(anyPeer, request.peer.begin());
    const auto body = encode(request);
    std::vector<char> list{0, static_cast<char>(contacts.size())};
    for (const auto& contact : contacts) list.insert(list.end(), contact.begin(), contact.end());
    const auto subscribe = [&](Connection& connection) {
        const auto socket = connection.socket;
        tcp_keepalive keepalive{1, 30'000, 3'000};
        DWORD returned{};
        WSAIoctl(socket, SIO_KEEPALIVE_VALS, &keepalive, sizeof(keepalive), nullptr, 0, &returned, nullptr, nullptr);
        Key challenge{}, mac{}, expected{};
        ReplyBytes receipt{};
        const auto deadline = Clock::now() + 5s;
        if (!exchange(socket, challenge, {}, deadline, stop) ||
            !proof(settings.key, 'C', challenge, body, {}, mac) ||
            !exchange(socket, {}, body, deadline, stop) || !exchange(socket, {}, mac, deadline, stop) ||
            !exchange(socket, receipt, {}, deadline, stop) || !exchange(socket, mac, {}, deadline, stop) ||
            !proof(settings.key, 'S', challenge, body, receipt, expected) || !matches(expected, mac) ||
            receipt != encode(Reply::waiting) ||
            !presence_proof(settings.key, 'L', challenge, body, list, mac) ||
            !exchange(socket, {}, list, deadline, stop) || !exchange(socket, {}, mac, deadline, stop)) return;

        const std::unique_ptr<void, decltype(&CloseHandle)> wake(CreateEventW(nullptr, TRUE, FALSE, nullptr), CloseHandle);
        const std::unique_ptr<void, decltype(&WSACloseEvent)> readable(WSACreateEvent(), WSACloseEvent);
        if (!wake || !readable || WSAEventSelect(socket, readable.get(), FD_READ | FD_CLOSE)) return;
        std::stop_callback cancel(stop, [&] { SetEvent(wake.get()); });
        const HANDLE events[]{wake.get(), readable.get()};
        std::uint64_t sequence = 0;
        while (!stop.stop_requested()) {
            char pending{};
            const auto peeked = recv(socket, &pending, 1, MSG_PEEK);
            if (peeked == 0 || (peeked < 0 && WSAGetLastError() != WSAEWOULDBLOCK)) return;
            if (peeked < 0) {
                if (WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) return;
                WSANETWORKEVENTS received{};
                if (WSAEnumNetworkEvents(socket, readable.get(), &received)) return;
                continue;
            }
            PresenceNotice notice{};
            const auto expires = Clock::now() + 5s;
            if (!exchange(socket, notice, {}, expires, stop) || !exchange(socket, mac, {}, expires, stop) ||
                !presence_proof(settings.key, 'N', challenge, body, notice, expected) || !matches(mac, expected)) return;
            std::uint64_t actual = 0;
            for (size_t index = 0; index < presenceSequenceSize; ++index)
                actual = (actual << 8) | static_cast<unsigned char>(notice[index]);
            const auto state = notice[presenceSequenceSize];
            const std::string_view contact(notice.data() + presenceSequenceSize + 1, idSize);
            if (actual != ++sequence || (state != '+' && state != '-') ||
                std::ranges::find(contacts, contact) == contacts.end()) return;
            changed(contact, state == '+');
        }
    };

    std::condition_variable_any retry;
    std::mutex mutex;
    auto delay = 1s;
    while (!stop.stop_requested()) {
        const auto started = Clock::now();
        try {
            auto connection = dial(settings, stop);
            subscribe(connection);
        } catch (const Error&) {
            // The relay can reconnect without changing LAN discovery.
        }
        if (stop.stop_requested()) return;
        changed({}, std::nullopt);
        if (Clock::now() - started >= 30s) delay = 1s;
        std::unique_lock lock(mutex);
        retry.wait_for(lock, stop, delay, [] { return false; });
        delay = std::min(delay * 2, 30s);
    }
}

} // namespace fw3::transfer::tunnel
