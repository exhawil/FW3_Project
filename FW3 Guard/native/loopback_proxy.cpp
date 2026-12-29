#include <winsock2.h>
#include "loopback_proxy.hpp"
#include "activity.hpp"
#include "ai_detection.hpp"
#include "connect_request.hpp"
#include "host_name.hpp"
#include "https_inspection.hpp"
#include "inspection_identity.hpp"
#include "network_settings.hpp"
#include "dpi.hpp"
#include "browser_compatibility.hpp"
#include "process_image.hpp"
#include "youtube_player.hpp"

#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>

#include <array>
#include <algorithm>
#include <atomic>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>

namespace fw3::guard {
namespace {

constexpr unsigned maxConnections = 32;
constexpr unsigned maxRelays = 48;
constexpr unsigned maxInspectionTunnels = 16;
constexpr unsigned maxDpiTunnels = 96;
constexpr DWORD headerTimeoutMs = 3000;

class Socket {
public:
    explicit Socket(SOCKET socket) : socket_(socket) {}
    ~Socket() { close(); }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    [[nodiscard]] SOCKET get() const { return socket_; }
    void close() {
        if (socket_ != INVALID_SOCKET) closesocket(release());
    }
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
    std::uint16_t port;
    PCCERT_CONTEXT certificate;
    InspectionAuthority* authority;
    HANDLE stop;
    std::atomic<unsigned> active = 0, relays = 0;
    std::atomic_bool dpi = false;
    std::atomic<unsigned> tunnels = 0;
    std::mutex clientMutex;
    std::array<std::optional<SOCKET>, maxConnections + maxRelays + maxDpiTunnels> clients{};
};

struct Connection {
    Socket socket;
    ProxyState& state;
    bool internal;
    bool tunnel = false;
    Connection(SOCKET owned, ProxyState& server, bool relay) : socket(owned), state(server), internal(relay) {
        const std::lock_guard lock(state.clientMutex);
        *std::ranges::find(state.clients, std::optional<SOCKET>{}) = owned;
    }
    ~Connection() {
        const std::lock_guard lock(state.clientMutex);
        *std::ranges::find(state.clients, std::optional{socket.get()}) = std::nullopt;
        if (tunnel) --state.tunnels;
        else --(internal ? state.relays : state.active);
    }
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

DWORD client_pid(SOCKET socket) {
    sockaddr_in client{}, proxy{};
    int clientBytes = sizeof(client), proxyBytes = sizeof(proxy);
    if (getpeername(socket, reinterpret_cast<sockaddr*>(&client), &clientBytes) == SOCKET_ERROR ||
        getsockname(socket, reinterpret_cast<sockaddr*>(&proxy), &proxyBytes) == SOCKET_ERROR ||
        client.sin_family != AF_INET || proxy.sin_family != AF_INET) return {};
    DWORD bytes = 0;
    if (GetExtendedTcpTable(nullptr, &bytes, FALSE, AF_INET, TCP_TABLE_OWNER_PID_CONNECTIONS, 0) !=
        ERROR_INSUFFICIENT_BUFFER) return {};
    for (int attempt = 0; attempt < 3 && bytes <= 4 * 1024 * 1024; ++attempt) {
        std::vector<DWORD> storage((bytes + sizeof(DWORD) - 1) / sizeof(DWORD));
        const auto status = GetExtendedTcpTable(storage.data(), &bytes, FALSE, AF_INET, TCP_TABLE_OWNER_PID_CONNECTIONS, 0);
        if (status == ERROR_INSUFFICIENT_BUFFER) continue;
        if (status != NO_ERROR) break;
        const auto table = reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(storage.data());
        for (DWORD i = 0; i < table->dwNumEntries; ++i) {
            const auto& row = table->table[i];
            if (row.dwLocalAddr == client.sin_addr.s_addr && row.dwRemoteAddr == proxy.sin_addr.s_addr &&
                static_cast<unsigned short>(row.dwLocalPort) == client.sin_port &&
                static_cast<unsigned short>(row.dwRemotePort) == proxy.sin_port && row.dwOwningPid) {
                return row.dwOwningPid;
            }
        }
        break;
    }
    return {};
}

std::wstring client_image_path(SOCKET socket) {
    const auto pid = client_pid(socket);
    return pid ? process_image_path(pid) : std::wstring{};
}

bool public_origin(const sockaddr* address) {
    if (address->sa_family == AF_INET6) {
        const auto& ip = reinterpret_cast<const sockaddr_in6*>(address)->sin6_addr;
        return (ip.u.Byte[0] & 0xe0) == 0x20;
    }
    if (address->sa_family != AF_INET) return false;
    const auto ip = ntohl(reinterpret_cast<const sockaddr_in*>(address)->sin_addr.s_addr);
    const auto a = ip >> 24, b = (ip >> 16) & 255;
    return a != 0 && a != 10 && a != 127 && a < 224 && !(a == 100 && b >= 64 && b <= 127) &&
        !(a == 169 && b == 254) && !(a == 172 && b >= 16 && b <= 31) && !(a == 192 && b == 168);
}

SOCKET connect_to_origin(std::string_view host, std::uint16_t port, HANDLE stop, bool publicOnly, std::string_view* failureStage = nullptr) {
    if (failureStage) *failureStage = "Tunnel DNS";
    const std::wstring name(host.begin(), host.end());
    const auto service = std::to_wstring(port);
    ADDRINFOEXW hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    hints.ai_flags = AI_NUMERICSERV;
    ADDRINFOEXW* result = nullptr;
    const std::unique_ptr<void, decltype(&CloseHandle)> done(CreateEventW(nullptr, TRUE, FALSE, nullptr), CloseHandle);
    if (!done) return INVALID_SOCKET;
    OVERLAPPED query{};
    query.hEvent = done.get();
    HANDLE queryHandle = nullptr;
    auto status = GetAddrInfoExW(name.c_str(), service.c_str(), NS_DNS, nullptr, &hints, &result, nullptr,
                                &query, nullptr, &queryHandle);
    if (status == WSA_IO_PENDING) {
        const HANDLE events[]{stop, done.get()};
        if (WaitForMultipleObjects(2, events, FALSE, 2200) != WAIT_OBJECT_0 + 1) {
            GetAddrInfoExCancel(&queryHandle);
            WaitForSingleObject(done.get(), INFINITE);
        }
        status = GetAddrInfoExOverlappedResult(&query);
    }
    const std::unique_ptr<ADDRINFOEXW, decltype(&FreeAddrInfoExW)> addresses(result, FreeAddrInfoExW);
    if (status != 0) return INVALID_SOCKET;
    if (failureStage) *failureStage = "Tunnel TCP connect";
    const auto deadline = GetTickCount64() + 2200;
    for (auto entry = addresses.get(); entry && GetTickCount64() < deadline &&
         WaitForSingleObject(stop, 0) == WAIT_TIMEOUT; entry = entry->ai_next) {
        if (publicOnly && !public_origin(entry->ai_addr)) continue;
        Socket socketCandidate(socket(entry->ai_family, SOCK_STREAM, IPPROTO_TCP));
        if (socketCandidate.get() == INVALID_SOCKET) continue;
        u_long nonblocking = 1;
        if (ioctlsocket(socketCandidate.get(), FIONBIO, &nonblocking) == SOCKET_ERROR) continue;
        if (connect(socketCandidate.get(), entry->ai_addr, static_cast<int>(entry->ai_addrlen)) != 0) {
            if (WSAGetLastError() != WSAEWOULDBLOCK) continue;
            WSAPOLLFD poll{socketCandidate.get(), POLLWRNORM, 0};
            if (WSAPoll(&poll, 1, 450) <= 0) continue;
            int failure = 0, bytes = sizeof(failure);
            if (getsockopt(socketCandidate.get(), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&failure), &bytes) ||
                failure || !(poll.revents & POLLWRNORM)) continue;
        }
        return socketCandidate.release();
    }
    return INVALID_SOCKET;
}

struct RelayBuffer {
    std::array<char, 16384> data{};
    int begin = 0;
    int end = 0;
    bool eof = false;
    std::string_view firstHost;
    int boundary = 0;
    bool empty() const { return begin == end; }
};

bool forward_buffer(SOCKET source, SOCKET destination, bool readable, bool writable, RelayBuffer& buffer, bool& progress) {
    if (readable) {
        const int received = recv(source, buffer.data.data(), static_cast<int>(buffer.data.size()), 0);
        if (received == SOCKET_ERROR && WSAGetLastError() != WSAEWOULDBLOCK) return false;
        if (received > 0) {
            buffer.begin = 0;
            buffer.end = received;
            progress = true;
        } else if (received == 0) {
            buffer.eof = true;
            shutdown(destination, SD_SEND);
        }
    }
    if (writable) {
        if (!buffer.firstHost.empty()) {
            buffer.boundary = hello_boundary({buffer.data.data(), size_t(buffer.end)}, buffer.firstHost);
            buffer.firstHost = {};
        }
        const int end = buffer.boundary > buffer.begin ? buffer.boundary : buffer.end;
        const int sent = send(destination, buffer.data.data() + buffer.begin, end - buffer.begin, 0);
        if (sent == SOCKET_ERROR && WSAGetLastError() != WSAEWOULDBLOCK) return false;
        if (sent > 0) {
            buffer.begin += sent;
            if (buffer.begin >= buffer.boundary) buffer.boundary = 0;
            progress = true;
        }
    }
    return true;
}

void relay_tls(SOCKET client, SOCKET origin, std::string_view initialBytes, HANDLE stop, std::string_view splitHost) {
    u_long nonblocking = 1;
    if (ioctlsocket(client, FIONBIO, &nonblocking) == SOCKET_ERROR) return;
    RelayBuffer upload{}, download{};
    if (!splitHost.empty()) {
        const int on = 1;
        setsockopt(origin, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof(on));
        upload.firstHost = splitHost;
    }
    if (initialBytes.size() > upload.data.size()) return;
    std::ranges::copy(initialBytes, upload.data.begin());
    upload.end = static_cast<int>(initialBytes.size());
    auto deadline = GetTickCount64() + 90000;
    while ((!upload.eof || !download.eof) && WaitForSingleObject(stop, 0) == WAIT_TIMEOUT &&
           GetTickCount64() < deadline) {
        fd_set readReady{}, writeReady{};
        if (!upload.eof && upload.empty()) FD_SET(client, &readReady);
        if (!download.eof && download.empty()) FD_SET(origin, &readReady);
        if (!upload.empty()) FD_SET(origin, &writeReady);
        if (!download.empty()) FD_SET(client, &writeReady);
        timeval timeout{0, 250000};
        const auto ready = select(0, &readReady, &writeReady, nullptr, &timeout);
        if (ready == SOCKET_ERROR) return;
        if (!ready) continue;
        bool progress = false;
        if (!forward_buffer(client, origin, FD_ISSET(client, &readReady), FD_ISSET(origin, &writeReady), upload, progress) ||
            !forward_buffer(origin, client, FD_ISSET(origin, &readReady), FD_ISSET(client, &writeReady), download, progress)) return;
        if (progress) deadline = GetTickCount64() + 90000;
    }
}

void tunnel_https(Connection& connection, const ConnectRequest& request, std::string_view bytes, bool appException, bool temporary = false) {
    const SOCKET client = connection.socket.get();
    auto& state = connection.state;
    const bool dpi = state.dpi.load();
    // Long-lived exception tunnels must not consume all browser request slots.
    if (state.tunnels.fetch_add(1) >= (dpi ? maxDpiTunnels : maxInspectionTunnels)) {
        --state.tunnels;
        respond(client, "503 Service Unavailable");
        return;
    }
    connection.tunnel = true;
    --state.active;
    std::string_view stage;
    const Socket origin(connect_to_origin(request.host, request.port, state.stop, !appException, &stage));
    if (origin.get() == INVALID_SOCKET) {
        const BlockDecision failure{BlockReason::inspectionFailure, stage};
        record_block(request.host, failure);
        record_request(request.host, {}, true, {failure});
        respond(client, "502 Bad Gateway");
        return;
    }
    send_all(client, "HTTP/1.1 200 Connection Established\r\n\r\n");
    record_request(request.host, {}, true, {{}, "FW3 Guard", temporary ? "Temporary HTTPS compatibility" : appException ? "Application HTTPS exception" : "HTTPS tunnel"});
    relay_tls(client, origin.get(), bytes.substr(request.headerBytes), state.stop,
              dpi ? std::string_view(request.host) : std::string_view{});
}

bool local_request(std::string_view bytes, std::string_view authority, std::string_view prefix) {
    if (!bytes.starts_with(prefix)) return false;
    const auto firstEnd = bytes.find("\r\n");
    if (firstEnd == bytes.npos) return false;
    auto requestSuffix = bytes.substr(prefix.size(), firstEnd - prefix.size());
    if (prefix == "GET /fw3guard.pac" && requestSuffix.starts_with("?v=")) {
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

void CALLBACK handle_connection(PTP_CALLBACK_INSTANCE instance, void* context) {
    const std::unique_ptr<Connection> connection(static_cast<Connection*>(context));
    if (WaitForSingleObject(connection->state.stop, 0) != WAIT_TIMEOUT) return;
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
    if (connection->internal) {
        // Only WinHTTP in this process may use the post-filter relay.
        if (request.status != ConnectParseStatus::ready || request.port != 443 ||
            !valid_hostname(request.host) || client_pid(client) != GetCurrentProcessId()) return;
        CallbackMayRunLong(instance);
        auto stop = connection->state.stop;
        const auto addresses = inspection_addresses(request.host);
        for (const auto& address : addresses) {
            Socket origin(connect_to_origin(address, request.port, stop, true));
            if (origin.get() == INVALID_SOCKET) continue;
            send_all(client, "HTTP/1.1 200 Connection Established\r\n\r\n");
            relay_tls(client, origin.get(), bytes.substr(request.headerBytes), stop, request.host);
            return;
        }
        // WinHTTP surfaces a failed proxy CONNECT as a response. Carry its
        // cause back to the request thread, which knows the original app.
        respond(client, addresses.empty() ? "502 FW3-Relay-DNS" : "502 FW3-Relay-TCP");
        return;
    }
    auto rules = connection->state.rules.load();
    if (request.status == ConnectParseStatus::otherMethod &&
        local_request(bytes,connection->state.pacAuthority,"GET /fw3guard.health")) {
        respond(client,"204 No Content");
        return;
    }
    if (request.status == ConnectParseStatus::otherMethod &&
        local_request(bytes, connection->state.pacAuthority, "GET /fw3guard.pac")) {
        respond(client, "200 OK", "application/x-ns-proxy-autoconfig", rules->pac);
        return;
    }
    if (request.status == ConnectParseStatus::otherMethod && connection->state.authority &&
        local_request(bytes, connection->state.pacAuthority, "GET /fw3guard.crl")) {
        const auto crl = connection->state.authority->signed_crl();
        if (crl.empty()) respond(client, "503 Service Unavailable");
        else respond(client, "200 OK", "application/pkix-crl", crl);
        return;
    }
    BlockHistoryClient historyClient(client, client_image_path);
    if (request.status == ConnectParseStatus::otherMethod && inspect_http(client, bytes, rules->policy)) return;
    if (request.status == ConnectParseStatus::ready) {
        const auto mode=rules->policy.client_mode();
        const auto action = rules->policy.app_action(request.host,mode,true);
        const auto reason=action==ConnectAction::inspect && (telemetryEnabled || hasVotes) ?
            activity_block(request.host,historyClient.executable()):std::string_view{};
        if (!reason.empty()) {
            BlockDecision blocked{BlockReason::builtIn,reason,request.host};
            record_block(request.host,blocked);
            record_request(request.host,{},true,{blocked});
            respond(client,"403 Forbidden");
        } else if (action == ConnectAction::block) {
            const auto decision = mode==AppMode::blocked ? BlockDecision{BlockReason::userPath,"App policy","Network blocked"} : rules->policy.host_block(request.host);
            record_block(request.host, decision);
            record_request(request.host, {}, true, {decision});
            respond(client, "403 Forbidden");
        } else if (action == ConnectAction::tunnel && request.port == 443 && valid_hostname(request.host) &&
                   request.host.find('.') != request.host.npos && request.host.find_first_not_of("0123456789.") != request.host.npos) {
            rules.reset();
            CallbackMayRunLong(instance);
            tunnel_https(*connection, request, bytes, false);
        } else if (action == ConnectAction::inspect && request.port == 443) {
            if (browserCompatibility.matches(request.host, historyClient, GetTickCount64()) && rules->policy.permits_temporary_tunnel(request.host)) {
                rules.reset();
                CallbackMayRunLong(instance);
                tunnel_https(*connection, request, bytes, false, true);
                return;
            }
            if (rules->policy.has_app_inspection_exception(request.host) &&
                rules->policy.skips_inspection_for_app(request.host, historyClient.executable())) {
                rules.reset();
                CallbackMayRunLong(instance);
                tunnel_https(*connection, request, bytes, true);
                return;
            }
            const auto leaf = connection->state.authority
                ? connection->state.authority->certificate_for(request.host, connection->state.port) : nullptr;
            const auto certificate = leaf ? leaf.get() : connection->state.certificate;
            if (certificate_matches_host(certificate, request.host)) {
                // A persistent TLS reader can wait between requests. Let the pool
                // dispatch new connections while this callback owns the socket.
                CallbackMayRunLong(instance);
                const BOOL noDelay=TRUE;
                setsockopt(client,IPPROTO_TCP,TCP_NODELAY,reinterpret_cast<const char*>(&noDelay),sizeof(noDelay));
                send_all(client, "HTTP/1.1 200 Connection Established\r\n\r\n");
                inspect_https(client, request, std::string_view(bytes).substr(request.headerBytes),
                              rules->policy, certificate, [&] {
                                  return connection->state.rules.load()==rules &&
                                      WaitForSingleObject(connection->state.stop,0)==WAIT_TIMEOUT;
                              });
            } else {
                record_block(request.host, {BlockReason::inspectionFailure, "Guard certificate issuance"});
                respond(client, "502 Bad Gateway");
            }
        } else {
            respond(client, "501 Not Implemented");
        }
    } else {
        respond(client, "400 Bad Request");
    }
}

std::uint16_t bind_listener(Socket& listener, std::uint16_t port) {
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

    return ntohs(address.sin_port);
}

bool listen_loopback(std::uint16_t port, FilterPolicy policy, PCCERT_CONTEXT certificate,
                     InspectionAuthority* authority, HANDLE stop,
                     const std::function<bool(std::uint16_t)>& ready, HANDLE refresh,
                     const std::function<bool()>& refreshBrowser) {
    Socket listener(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    const auto actualPort = bind_listener(listener, port);
    if (!actualPort) return false;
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
    const auto startupSettings = read_network_settings();
    configure_activity(startupSettings.activity);
    telemetryEnabled=startupSettings.telemetry;
    publish_votes(startupSettings.votes);
    configure_inspection_dns(startupSettings,true);
    browserCompatibility.configure(startupSettings.autoCompatibility);
    policy = policy.with_apps(startupSettings.apps).with_default_allowed_sites(startupSettings.defaultAllowedSites)
        .with_youtube(startupSettings.youtube)
        .with_inspected_domains(startupSettings.inspectedDomains)
        .with_app_inspection_exceptions(startupSettings.appInspectionExceptions)
        .with_request_inspection_exceptions(startupSettings.requestInspectionExceptions);
    if (refresh) policy = policy.with_quick_exceptions(quick_exceptions());
    auto pac = policy.proxy_auto_config(actualPort, startupSettings.dpiProtection);
    if (pac.size() >= maxPacBytes) {
        policy = policy.with_downloaded({});
        pac = policy.proxy_auto_config(actualPort, startupSettings.dpiProtection);
    }
    ProxyState state{std::atomic<std::shared_ptr<const LivePolicy>>{
                         std::make_shared<LivePolicy>(LivePolicy{std::move(policy), std::move(pac)})},
                     "127.0.0.1:" + std::to_string(actualPort), actualPort, certificate, authority, stop};
    const std::unique_ptr<void,decltype(&CloseHandle)> aiChange(refresh?detection::change_event():nullptr,CloseHandle);
    std::unique_ptr<Socket> relay;
    const std::unique_ptr<void,decltype(&CloseHandle)> relayEvent(CreateEventW(nullptr, TRUE, FALSE, nullptr),CloseHandle);
    std::uint16_t relayPort = 0;
    auto setDpi = [&](bool enabled) {
        if (enabled == state.dpi) return true;
        if (enabled && !relay) {
            auto candidate = std::make_unique<Socket>(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
            relayPort = bind_listener(*candidate, 0);
            if (!relayPort || !relayEvent || WSAEventSelect(candidate->get(), relayEvent.get(), FD_ACCEPT)) return false;
            relay = std::move(candidate);
        }
        if (!configure_dpi_relay(enabled ? relayPort : 0)) return false;
        state.dpi = enabled;
        return true;
    };
    const std::unique_ptr<void,decltype(&CloseHandle)> activityChange(
        refresh?CreateEventW(nullptr,FALSE,FALSE,activityEvent):nullptr,CloseHandle);
    std::array<HANDLE, 7> signals{stop, acceptSignal, relayEvent.get(), refresh, aiChange.get(), nullptr,nullptr};
    bool success = WSAEventSelect(listener.get(), acceptSignal, FD_ACCEPT) == 0;
    if (success) success = relayEvent && setDpi(startupSettings.dpiProtection) && ready(actualPort);
    if (success && refresh) detection::refresh();
    while (success) {
        signals[5]=detection::worker_handle();
        DWORD count=aiChange ? (signals[5]?6:5) : (refresh?4:3);
        const DWORD policyIndex=count;
        if (activityChange) signals[count++]=activityChange.get();
        const auto signal = WaitForMultipleObjects(count, signals.data(), FALSE, INFINITE);
        if (signal == WAIT_OBJECT_0) break;
        if (activityChange && signal==WAIT_OBJECT_0+policyIndex) {
            auto settings=read_network_settings();
            telemetryEnabled=settings.telemetry;
            publish_votes(settings.votes);
            configure_activity(settings.activity);
            continue;
        }
        if (signal == WAIT_OBJECT_0+5) {detection::worker_exited();continue;}
        if (signal == WAIT_OBJECT_0+4) {detection::refresh();continue;}
        if (signal == WAIT_OBJECT_0 + 3) {
            ResetEvent(refresh);
            if (!aiChange) detection::refresh();
            const auto settings = read_network_settings();
            configure_activity(settings.activity);
            telemetryEnabled=settings.telemetry;
            publish_votes(settings.votes);
            const bool resetPools=configure_inspection_dns(settings);
            if (resetPools && state.dpi && settings.dpiProtection) (void)configure_dpi_relay(relayPort);
            browserCompatibility.configure(settings.autoCompatibility);
            const bool previousDpi = state.dpi.load();
            const auto previous = state.rules.load();
            const auto replacement = read_filter_cache().rules;
            const auto oldRules = previous->policy.downloaded();
            const auto exceptions = quick_exceptions();
            const bool changed = replacement && replacement != oldRules && (!oldRules || *replacement != *oldRules);
            // Per-app inspection and player settings are evaluated after PAC routing.
            const bool sameRoutes=!changed && previousDpi==settings.dpiProtection &&
                exceptions==previous->policy.quick_hosts() &&
                settings.defaultAllowedSites==previous->policy.uses_default_allowed_sites() &&
                settings.inspectedDomains==previous->policy.inspected_domains();
            if (sameRoutes && settings.apps==previous->policy.apps() &&
                settings.youtube==previous->policy.youtube() &&
                settings.appInspectionExceptions == previous->policy.app_inspection_exceptions() &&
                settings.requestInspectionExceptions == previous->policy.request_inspection_exceptions()) continue;
            auto updated = previous->policy.with_apps(settings.apps).with_downloaded(changed ? replacement : oldRules)
                .with_quick_exceptions(exceptions).with_default_allowed_sites(settings.defaultAllowedSites)
                .with_youtube(settings.youtube)
                .with_inspected_domains(settings.inspectedDomains)
                .with_app_inspection_exceptions(settings.appInspectionExceptions)
                .with_request_inspection_exceptions(settings.requestInspectionExceptions);
            auto newPac = sameRoutes ? previous->pac : updated.proxy_auto_config(actualPort, settings.dpiProtection);
            if (newPac.size() >= maxPacBytes) continue;
            if (WaitForSingleObject(stop, 0) != WAIT_TIMEOUT) break;
            if (!setDpi(settings.dpiProtection)) continue;
            const bool pacChanged = previous->pac != newPac;
            state.rules.store(std::make_shared<LivePolicy>(LivePolicy{std::move(updated), std::move(newPac)}));
            if (pacChanged && !refreshBrowser()) {
                state.rules.store(previous);
                setDpi(previousDpi);
            }
            continue;
        }
        WSANETWORKEVENTS events{};
        const bool internal = signal == WAIT_OBJECT_0 + 2 && relay;
        auto& source = internal ? *relay : listener;
        if ((!internal && signal != WAIT_OBJECT_0 + 1) ||
            WSAEnumNetworkEvents(source.get(), internal ? relayEvent.get() : acceptSignal, &events) != 0) {
            success = false;
            break;
        }
        Socket client(accept(source.get(), nullptr, nullptr));
        auto& active = internal ? state.relays : state.active;
        if (client.get() == INVALID_SOCKET || active >= (internal ? maxRelays : maxConnections)) continue;
        // Accepted sockets inherit the listener's event selection.
        if (WSAEventSelect(client.get(), nullptr, 0) == SOCKET_ERROR) continue;
        ++active;
        Connection* pending = new (std::nothrow) Connection(client.release(), state, internal);
        if (!pending) {
            --active;
        } else if (!TrySubmitThreadpoolCallback(handle_connection, pending, &environment)) {
            delete pending;
        }
    }
    WSAEventSelect(listener.get(), nullptr, 0);
    listener.close();
    stop_preparation();
    configure_dpi_relay(0);
    relay.reset();
    WSACloseEvent(acceptSignal);
    {
        const std::lock_guard lock(state.clientMutex);
        for (const auto& client : state.clients) {
            if (client) shutdown(*client, SD_BOTH);
        }
    }
    CloseThreadpoolCleanupGroupMembers(group, FALSE, nullptr);
    browserCompatibility.configure(false);
    if (refresh) detection::shutdown();
    CloseThreadpoolCleanupGroup(group);
    DestroyThreadpoolEnvironment(&environment);
    return success;
}

} // namespace

bool run_loopback_proxy(HANDLE stop, std::uint16_t port, FilterPolicy policy,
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
    const bool success = listen_loopback(port, std::move(policy), certificate.get(), authority.get(), stop, ready,
                                         refresh, refreshBrowser);
    WSACleanup();
    return success;
}

bool serve_loopback_proxy(std::uint16_t port, FilterPolicy policy, std::string_view inspectionThumbprint) {
    const auto stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    stopSignal = stop;
    const bool registered = stop && SetConsoleCtrlHandler(stop_console, TRUE);
    const bool success = registered && run_loopback_proxy(stop, port, std::move(policy), inspectionThumbprint, [](auto boundPort) {
        std::cout << boundPort << std::endl;
        return true;
    });
    if (registered) SetConsoleCtrlHandler(stop_console, FALSE);
    stopSignal = nullptr;
    if (stop) CloseHandle(stop);
    return success;
}

} // namespace fw3::guard
