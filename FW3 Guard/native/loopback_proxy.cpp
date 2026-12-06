#include <winsock2.h>
#include "loopback_proxy.hpp"
#include "connect_request.hpp"
#include "host_name.hpp"
#include "https_inspection.hpp"
#include "inspection_identity.hpp"
#include "network_settings.hpp"

#include <ws2tcpip.h>
#include <windows.h>

#include <array>
#include <algorithm>
#include <atomic>
#include <iostream>
#include <memory>

namespace fw3::guard {
namespace {

constexpr unsigned maxConnections = 32;
constexpr DWORD headerTimeoutMs = 3000;

class Socket {
public:
    explicit Socket(SOCKET socket) : socket_(socket) {}
    ~Socket() { if (socket_ != INVALID_SOCKET) closesocket(socket_); }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    [[nodiscard]] SOCKET get() const { return socket_; }
    [[nodiscard]] SOCKET release() {
        const auto socket = socket_;
        socket_ = INVALID_SOCKET;
        return socket;
    }
private:
    SOCKET socket_;
};

struct LivePolicy {
    FilterPolicy policy;
    std::string pac;
};

struct ProxyState {
    std::atomic<std::shared_ptr<const LivePolicy>> rules;
    std::string pacAuthority;
    PCCERT_CONTEXT certificate;
    InspectionAuthority* authority;
    std::atomic<unsigned> active = 0;
};

struct Connection {
    Socket socket;
    ProxyState& state;
    Connection(SOCKET owned, ProxyState& server) : socket(owned), state(server) {}
    ~Connection() { --state.active; }
};

std::atomic<HANDLE> stopSignal = nullptr;

BOOL WINAPI stop_console(DWORD event) {
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT) return FALSE;
    const auto signal = stopSignal.load();
    return signal && SetEvent(signal);
}

void send_all(SOCKET socket, std::string_view bytes) {
    while (!bytes.empty()) {
        const int sent = send(socket, bytes.data(), static_cast<int>(bytes.size()), 0);
        if (sent <= 0) return;
        bytes.remove_prefix(static_cast<std::size_t>(sent));
    }
}

void respond(SOCKET socket, std::string_view status, std::string_view type = "text/plain",
             std::string_view body = {}) {
    std::string response = "HTTP/1.1 ";
    response.append(status);
    response += "\r\nConnection: close\r\nCache-Control: no-store\r\nContent-Type: ";
    response.append(type);
    response += "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n";
    response.append(body);
    send_all(socket, response);
}

bool is_pac_request(std::string_view bytes, std::string_view authority) {
    constexpr std::string_view prefix = "GET /fw3guard.pac";
    if (!bytes.starts_with(prefix)) return false;
    const auto firstEnd = bytes.find("\r\n");
    if (firstEnd == bytes.npos) return false;
    auto requestSuffix = bytes.substr(prefix.size(), firstEnd - prefix.size());
    if (requestSuffix.starts_with("?v=")) {
        requestSuffix.remove_prefix(3);
        const auto space = requestSuffix.find(' ');
        if (space == 0 || space > 20 || !std::ranges::all_of(requestSuffix.substr(0, space), [](char c) {
            return c >= '0' && c <= '9';
        })) return false;
        requestSuffix.remove_prefix(space);
    }
    if (requestSuffix != " HTTP/1.1" && requestSuffix != " HTTP/1.0") return false;
    bytes.remove_prefix(firstEnd + 2);
    bool matched = false;
    for (;;) {
        const auto end = bytes.find("\r\n");
        if (end == 0) return matched;
        if (end == bytes.npos) return false;
        const auto line = bytes.substr(0, end);
        bytes.remove_prefix(end + 2);
        const auto colon = line.find(':');
        if (colon == line.npos) return false;
        if (ascii_lower(line.substr(0, colon)) != "host") continue;
        const auto value = line.find_first_not_of(" \t", colon + 1);
        if (matched || value == line.npos || line.substr(value) != authority) return false;
        matched = true;
    }
}

void CALLBACK handle_connection(PTP_CALLBACK_INSTANCE, void* context) {
    const std::unique_ptr<Connection> connection(static_cast<Connection*>(context));
    const auto client = connection->socket.get();
    u_long blocking = 0;
    if (ioctlsocket(client, FIONBIO, &blocking) == SOCKET_ERROR) return;
    const DWORD sendTimeout = 1000;
    if (setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&sendTimeout),
                   sizeof(sendTimeout)) == SOCKET_ERROR) return;
    const auto deadline = GetTickCount64() + headerTimeoutMs;
    std::string bytes;
    std::array<char, 4096> input{};
    ConnectRequest request;
    while (request.status == ConnectParseStatus::incomplete) {
        const auto now = GetTickCount64();
        if (now >= deadline) return;
        const auto timeout = static_cast<DWORD>(deadline - now);
        if (setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout),
                       sizeof(timeout)) == SOCKET_ERROR) return;
        const int received = recv(client, input.data(), static_cast<int>(input.size()), 0);
        if (received <= 0) return;
        bytes.append(input.data(), static_cast<std::size_t>(received));
        request = parse_connect_request(bytes);
    }
    const auto rules = connection->state.rules.load();
    if (request.status == ConnectParseStatus::otherMethod &&
        is_pac_request(bytes, connection->state.pacAuthority)) {
        respond(client, "200 OK", "application/x-ns-proxy-autoconfig", rules->pac);
        return;
    }
    if (request.status == ConnectParseStatus::otherMethod && inspect_http(client, bytes, rules->policy)) return;
    if (request.status == ConnectParseStatus::ready) {
        const auto action = rules->policy.connect_action(request.host);
        if (action == ConnectAction::block) {
            record_block(request.host, rules->policy.host_block(request.host));
            respond(client, "403 Forbidden");
        } else if (action == ConnectAction::inspect && request.port == 443) {
            const auto leaf = connection->state.authority
                ? connection->state.authority->certificate_for(request.host) : nullptr;
            const auto certificate = leaf ? leaf.get() : connection->state.certificate;
            if (certificate_matches_host(certificate, request.host)) {
                if (is_naver_resource_host(request.host)) {
                    const BOOL noDelay = TRUE;
                    setsockopt(client, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));
                }
                send_all(client, "HTTP/1.1 200 Connection Established\r\n\r\n");
                inspect_https(client, request, std::string_view(bytes).substr(request.headerBytes),
                              rules->policy, certificate);
            } else {
                record_block(request.host, {BlockReason::inspectionFailure, "FW3 Guard"});
                respond(client, "502 Bad Gateway");
            }
        } else {
            respond(client, "501 Not Implemented");
        }
    } else {
        respond(client, "400 Bad Request");
    }
}

bool listen_loopback(std::uint16_t port, const FilterPolicy& policy, PCCERT_CONTEXT certificate,
                     InspectionAuthority* authority, HANDLE stop,
                     const std::function<bool(std::uint16_t)>& ready, HANDLE refresh,
                     const std::function<bool()>& refreshBrowser) {
    const Socket listener(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (listener.get() == INVALID_SOCKET) return false;
    int exclusive = 1;
    if (setsockopt(listener.get(), SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive),
                   sizeof(exclusive)) == SOCKET_ERROR) return false;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);
    int addressBytes = sizeof(address);
    if (bind(listener.get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR ||
        getsockname(listener.get(), reinterpret_cast<sockaddr*>(&address), &addressBytes) == SOCKET_ERROR ||
        listen(listener.get(), SOMAXCONN) == SOCKET_ERROR) return false;

    const auto acceptSignal = WSACreateEvent();
    if (acceptSignal == WSA_INVALID_EVENT) return false;
    const auto group = CreateThreadpoolCleanupGroup();
    if (!group) {
        WSACloseEvent(acceptSignal);
        return false;
    }
    TP_CALLBACK_ENVIRON environment{};
    InitializeThreadpoolEnvironment(&environment);
    SetThreadpoolCallbackCleanupGroup(&environment, group, nullptr);
    const auto actualPort = ntohs(address.sin_port);
    const auto startupSettings = read_network_settings();
    if (certificate) configure_inspection_dns(startupSettings);
    const auto configuredPolicy = policy.with_default_allowed_sites(startupSettings.defaultAllowedSites);
    const auto initialPolicy = refresh ? configuredPolicy.with_quick_exceptions(quick_exceptions()) : configuredPolicy;
    auto pac = initialPolicy.proxy_auto_config(actualPort);
    const std::shared_ptr<const LivePolicy> initial = pac.size() < maxPacBytes
        ? std::make_shared<LivePolicy>(LivePolicy{initialPolicy, std::move(pac)})
        : std::make_shared<LivePolicy>(LivePolicy{initialPolicy.with_downloaded({}),
            initialPolicy.with_downloaded({}).proxy_auto_config(actualPort)});
    ProxyState state{std::atomic<std::shared_ptr<const LivePolicy>>{initial},
                     "127.0.0.1:" + std::to_string(actualPort), certificate, authority};
    const std::array<HANDLE, 3> signals{stop, acceptSignal, refresh};
    bool success = WSAEventSelect(listener.get(), acceptSignal, FD_ACCEPT) == 0;
    if (success) success = ready(actualPort);
    while (success) {
        const auto signal = WaitForMultipleObjects(refresh ? 3 : 2, signals.data(), FALSE, INFINITE);
        if (signal == WAIT_OBJECT_0) break;
        if (signal == WAIT_OBJECT_0 + 2) {
            ResetEvent(refresh);
            const auto settings = read_network_settings();
            if (certificate) configure_inspection_dns(settings);
            const auto previous = state.rules.load();
            const auto replacement = read_filter_cache().rules;
            const auto oldRules = previous->policy.downloaded();
            const auto exceptions = quick_exceptions();
            const bool changed = replacement && (!oldRules || *replacement != *oldRules);
            if (!changed && exceptions == previous->policy.quick_hosts() &&
                settings.defaultAllowedSites == previous->policy.uses_default_allowed_sites()) continue;
            auto updated = previous->policy.with_downloaded(changed ? replacement : oldRules)
                .with_quick_exceptions(exceptions).with_default_allowed_sites(settings.defaultAllowedSites);
            auto newPac = updated.proxy_auto_config(actualPort);
            if (newPac.size() >= maxPacBytes) continue;
            if (WaitForSingleObject(stop, 0) != WAIT_TIMEOUT) break;
            state.rules.store(std::make_shared<LivePolicy>(LivePolicy{std::move(updated), std::move(newPac)}));
            if (!refreshBrowser()) state.rules.store(previous);
            continue;
        }
        WSANETWORKEVENTS events{};
        if (signal != WAIT_OBJECT_0 + 1 || WSAEnumNetworkEvents(listener.get(), acceptSignal, &events) != 0) {
            success = false;
            break;
        }
        Socket client(accept(listener.get(), nullptr, nullptr));
        if (client.get() == INVALID_SOCKET || state.active >= maxConnections) continue;
        // Accepted sockets inherit the listener's event selection.
        if (WSAEventSelect(client.get(), nullptr, 0) == SOCKET_ERROR) continue;
        ++state.active;
        Connection* pending = new (std::nothrow) Connection(client.release(), state);
        if (!pending) {
            --state.active;
        } else if (!TrySubmitThreadpoolCallback(handle_connection, pending, &environment)) {
            delete pending;
        }
    }
    CloseThreadpoolCleanupGroupMembers(group, FALSE, nullptr);
    CloseThreadpoolCleanupGroup(group);
    DestroyThreadpoolEnvironment(&environment);
    WSAEventSelect(listener.get(), nullptr, 0);
    WSACloseEvent(acceptSignal);
    return success;
}

} // namespace

bool run_loopback_proxy(HANDLE stop, std::uint16_t port, const FilterPolicy& policy,
                        std::string_view inspectionThumbprint, const std::function<bool(std::uint16_t)>& ready,
                        HANDLE refresh, const std::function<bool()>& refreshBrowser) {
    const InspectionCertificate certificate(inspectionThumbprint);
    if (!inspectionThumbprint.empty() && !certificate.get()) return false;
    std::unique_ptr<InspectionAuthority> authority;
    if (policy.inspects_all()) {
        authority = std::make_unique<InspectionAuthority>(certificate.get());
        if (!authority->ready()) return false;
    }
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return false;
    const bool success = listen_loopback(port, policy, certificate.get(), authority.get(), stop, ready, refresh, refreshBrowser);
    WSACleanup();
    return success;
}

bool serve_loopback_proxy(std::uint16_t port, const FilterPolicy& policy, std::string_view inspectionThumbprint) {
    const auto stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    stopSignal = stop;
    const bool registered = stop && SetConsoleCtrlHandler(stop_console, TRUE);
    const bool success = registered && run_loopback_proxy(stop, port, policy, inspectionThumbprint, [](auto boundPort) {
        std::cout << boundPort << std::endl;
        return true;
    });
    if (registered) SetConsoleCtrlHandler(stop_console, FALSE);
    stopSignal = nullptr;
    if (stop) CloseHandle(stop);
    return success;
}

} // namespace fw3::guard
