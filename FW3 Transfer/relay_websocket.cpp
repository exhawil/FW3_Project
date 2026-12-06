#include "relay_websocket.hpp"
#include "relay_client.hpp"
#include "transfer.hpp"
#include "wait_stop.hpp"

#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <winhttp.h>
#include <ws2tcpip.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cctype>
#include <fstream>
#include <list>
#include <memory>
#include <mutex>
#include <span>
#include <sstream>
#include <thread>

namespace fw3::transfer::web_relay {
namespace {
using namespace std::chrono_literals;
constexpr std::string_view path = "/fw3-relay";
constexpr wchar_t widePath[] = L"/fw3-relay";
constexpr size_t frameLimit = 1024 * 1024;

using Tcp = tunnel::Connection;
using Http = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;

struct AsyncHttp {
    const Handle read{CreateEventW(nullptr, FALSE, FALSE, nullptr), CloseHandle};
    const Handle written{CreateEventW(nullptr, FALSE, FALSE, nullptr), CloseHandle};
    const Handle stopped{CreateEventW(nullptr, TRUE, FALSE, nullptr), CloseHandle};
    const Handle closed{CreateEventW(nullptr, TRUE, FALSE, nullptr), CloseHandle};
    Http handle{nullptr, WinHttpCloseHandle};
    WINHTTP_WEB_SOCKET_STATUS received{};
    std::atomic<SOCKET> socket{INVALID_SOCKET};
    bool watching{};

    AsyncHttp() {
        if (!read || !written || !stopped || !closed) throw Error{L"Cloudflare 연결 이벤트를 만들 수 없습니다.", true};
    }
    ~AsyncHttp() {
        handle.reset();
        // WinHTTP can still access the context and I/O buffers until the final callback.
        if (watching) WaitForSingleObject(closed.get(), INFINITE);
    }
    bool watch() {
        constexpr DWORD notifications = WINHTTP_CALLBACK_FLAG_HANDLES | WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS;
        watching = WinHttpSetStatusCallback(handle.get(), callback, notifications, 0) != WINHTTP_INVALID_STATUS_CALLBACK;
        return watching;
    }
    bool wait(HANDLE completed, DWORD timeout = INFINITE) const {
        const HANDLE events[]{stopped.get(), completed};
        return WaitForMultipleObjects(2, events, FALSE, timeout) == WAIT_OBJECT_0 + 1;
    }
    void cancel() const noexcept {
        SetEvent(stopped.get());
        const auto local = socket.load();
        if (local != INVALID_SOCKET) shutdown(local, SD_BOTH);
    }
    static void CALLBACK callback(HINTERNET, DWORD_PTR context, DWORD status, void* information, DWORD size) noexcept {
        if (!context) return;
        auto& io = *reinterpret_cast<AsyncHttp*>(context);
        switch (status) {
        case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
        case WINHTTP_CALLBACK_STATUS_WRITE_COMPLETE: SetEvent(io.written.get()); break;
        case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE: SetEvent(io.read.get()); break;
        case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
            if (information && size == sizeof(io.received)) {
                io.received = *static_cast<const WINHTTP_WEB_SOCKET_STATUS*>(information);
                SetEvent(io.read.get());
            } else io.cancel();
            break;
        case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR: io.cancel(); break;
        case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING: SetEvent(io.closed.get()); break;
        }
    }
};

sockaddr_in loopback(unsigned endpointPort) {
    sockaddr_in result{};
    result.sin_family = AF_INET;
    result.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    result.sin_port = htons(static_cast<u_short>(endpointPort));
    return result;
}

bool write(SOCKET socket, std::span<const char> bytes) {
    while (!bytes.empty()) {
        int count = ::send(socket, bytes.data(), static_cast<int>(bytes.size()), 0);
        if (count <= 0) return false;
        bytes = bytes.subspan(count);
    }
    return true;
}

bool read(SOCKET socket, std::span<char> bytes) {
    while (!bytes.empty()) {
        int count = recv(socket, bytes.data(), static_cast<int>(bytes.size()), 0);
        if (count <= 0) return false;
        bytes = bytes.subspan(count);
    }
    return true;
}

void low_latency(SOCKET socket) {
    const BOOL enabled = TRUE;
    setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&enabled), sizeof(enabled));
}

std::string accept_key(std::string_view key) {
    std::string challenge(key);
    challenge += "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    std::array<BYTE, 20> digest{};
    DWORD digestSize = static_cast<DWORD>(digest.size());
    if (!CryptHashCertificate2(BCRYPT_SHA1_ALGORITHM, 0, nullptr,
        reinterpret_cast<const BYTE*>(challenge.data()), static_cast<DWORD>(challenge.size()),
        digest.data(), &digestSize)) return {};
    std::array<char, 32> base64{};
    DWORD size = static_cast<DWORD>(base64.size());
    if (!CryptBinaryToStringA(digest.data(), static_cast<DWORD>(digest.size()),
        CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, base64.data(), &size)) return {};
    return base64.data();
}

bool upgrade(SOCKET socket) {
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + 5s;
    std::string request;
    while (!request.ends_with("\r\n\r\n")) {
        if (request.size() == 8192 || Clock::now() >= deadline) return false;
        const DWORD timeout = 1000;
        setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
        char next{};
        if (!read(socket, {&next, 1})) return false;
        request += next;
    }
    if (!request.starts_with(std::string("GET ") + std::string(path) + " HTTP/1.1\r\n")) return false;
    std::string key;
    bool websocket{}, version{}, connection{};
    for (auto start = request.find("\r\n") + 2; start < request.size() - 2;) {
        const auto end = request.find("\r\n", start);
        const auto split = request.find(':', start);
        if (split >= end) return false;
        auto name = request.substr(start, split - start);
        std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        auto value = std::string_view(request).substr(split + 1, end - split - 1);
        const auto first = value.find_first_not_of(" \t");
        if (first != value.npos) value = value.substr(first, value.find_last_not_of(" \t") - first + 1);
        if (name == "sec-websocket-key") {
            if (!key.empty()) return false;
            key = value;
        } else if (name == "sec-websocket-version") version = value == "13";
        else if (name == "upgrade" || name == "connection") {
            std::string lower(value);
            std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (name == "upgrade") websocket = lower == "websocket";
            else connection = lower.find("upgrade") != lower.npos;
        }
        start = end + 2;
    }
    if (!websocket || !version || !connection || key.size() != 24 ||
        !std::ranges::all_of(key, [](unsigned char c) {
            return std::isalnum(c) || c == '+' || c == '/' || c == '=';
        })) return false;
    const auto accepted = accept_key(key);
    const DWORD timeout = 0;
    setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    return !accepted.empty() && write(socket, std::string("HTTP/1.1 101 Switching Protocols\r\n"
        "Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ") + accepted + "\r\n\r\n");
}

class BridgeIo {
public:
    explicit BridgeIo(std::stop_token stop) : cancelled_(stop) {
        if (!cancelled_ || !completed_) throw Error{L"중계 스트림 대기를 설정할 수 없습니다."};
    }

    DWORD receive(SOCKET socket, std::span<char> bytes) {
        return transfer(socket, bytes.data(), static_cast<ULONG>(bytes.size()), false);
    }

    bool read_exact(SOCKET socket, std::span<char> bytes) {
        while (!bytes.empty()) {
            const auto count = receive(socket, bytes);
            if (!count) return false;
            bytes = bytes.subspan(count);
        }
        return true;
    }

    bool send_all(SOCKET socket, std::span<const char> bytes) {
        while (!bytes.empty()) {
            const auto count = transfer(socket, const_cast<char*>(bytes.data()), static_cast<ULONG>(bytes.size()), true);
            if (!count) return false;
            bytes = bytes.subspan(count);
        }
        return true;
    }

private:
    StopEvent cancelled_;
    Handle completed_{CreateEventW(nullptr, TRUE, FALSE, nullptr), CloseHandle};

    DWORD transfer(SOCKET socket, char* bytes, ULONG length, bool sending) {
        if (WaitForSingleObject(cancelled_.get(), 0) != WAIT_TIMEOUT) return 0;
        ResetEvent(completed_.get());
        OVERLAPPED operation{};
        operation.hEvent = completed_.get();
        WSABUF buffer{length, bytes};
        DWORD size{}, flags{};
        const int result = sending ? WSASend(socket, &buffer, 1, &size, 0, &operation, nullptr)
                                   : WSARecv(socket, &buffer, 1, &size, &flags, &operation, nullptr);
        if (result == 0) return size;
        if (WSAGetLastError() != WSA_IO_PENDING) return 0;
        const HANDLE events[]{cancelled_.get(), completed_.get()};
        if (WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) {
            CancelIoEx(reinterpret_cast<HANDLE>(socket), &operation);
            WSAGetOverlappedResult(socket, &operation, &size, TRUE, &flags);
            return 0;
        }
        return WSAGetOverlappedResult(socket, &operation, &size, FALSE, &flags) ? size : 0;
    }
};

bool send_frame(BridgeIo& io, SOCKET socket, std::mutex& guard, unsigned type, std::span<const char> bytes) {
    std::array<char, 4> header{static_cast<char>(0x80 | type), static_cast<char>(bytes.size())};
    size_t length = 2;
    if (bytes.size() >= 126) {
        header[1] = 126;
        header[2] = static_cast<char>(bytes.size() >> 8);
        header[3] = static_cast<char>(bytes.size());
        length = 4;
    }
    std::lock_guard hold(guard);
    return io.send_all(socket, std::span(header).first(length)) && io.send_all(socket, bytes);
}

void bridge(SOCKET websocket, unsigned relayPort, std::stop_token stop) {
    std::stop_callback closeWebsocket(stop, [=] { shutdown(websocket, SD_BOTH); });
    if (!upgrade(websocket)) {
        write(websocket, std::string_view("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"));
        return;
    }
    Tcp relay;
    relay.socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    const auto target = loopback(relayPort);
    if (relay.socket == INVALID_SOCKET || ::connect(relay.socket,
        reinterpret_cast<const sockaddr*>(&target), sizeof(target)) != 0) return;
    low_latency(websocket);
    low_latency(relay.socket);
    std::stop_source bridgeStop;
    std::stop_callback cancelBridge(stop, [&] { bridgeStop.request_stop(); });
    BridgeIo inbound(bridgeStop.get_token()), outboundIo(bridgeStop.get_token());
    std::mutex guard;
    std::jthread outbound([&] {
        std::array<char, 32 * 1024> buffer{};
        while (const auto size = outboundIo.receive(relay.socket, buffer)) {
            if (!send_frame(outboundIo, websocket, guard, 2, std::span(buffer).first(size))) break;
        }
        bridgeStop.request_stop();
    });
    std::array<char, 32 * 1024> buffer{};
    bool fragmented{};
    while (!bridgeStop.stop_requested()) {
        std::array<char, 2> header{};
        if (!inbound.read_exact(websocket, header)) break;
        const unsigned flags = static_cast<unsigned char>(header[0]), meta = static_cast<unsigned char>(header[1]);
        const unsigned op = flags & 15;
        const bool control = op >= 8;
        if ((flags & 0x70) || !(meta & 128) || (control && (!(flags & 128) || (meta & 127) > 125)) ||
            (op != 0 && op != 2 && op != 8 && op != 9 && op != 10) ||
            (!control && ((op == 0) != fragmented))) break;
        size_t size = meta & 127;
        if (size >= 126) {
            std::array<char, 8> extended{};
            const auto length = size == 126 ? 2u : 8u;
            if (!inbound.read_exact(websocket, std::span(extended).first(length))) break;
            size = 0;
            for (auto byte : std::span(extended).first(length)) {
                size = (size << 8) | static_cast<unsigned char>(byte);
                if (size > frameLimit) break;
            }
            if (size > frameLimit) break;
        }
        std::array<char, 4> mask{};
        if (!inbound.read_exact(websocket, mask)) break;
        if (op == 8) break;
        if (!control) fragmented = !(flags & 128);
        bool complete = true;
        for (size_t offset = 0; offset < size;) {
            auto chunk = std::span(buffer).first(std::min(buffer.size(), size - offset));
            if (!inbound.read_exact(websocket, chunk)) { complete = false; break; }
            for (size_t i = 0; i < chunk.size(); ++i) chunk[i] ^= mask[(offset + i) % mask.size()];
            if ((!control && !inbound.send_all(relay.socket, chunk)) ||
                (op == 9 && !send_frame(inbound, websocket, guard, 10, chunk))) { complete = false; break; }
            offset += chunk.size();
        }
        if (!complete || (op == 9 && size == 0 && !send_frame(inbound, websocket, guard, 10, {}))) break;
    }
    bridgeStop.request_stop();
}

std::wstring http_upgrade(std::wstring_view hostname, Http& session, Http& server, AsyncHttp& websocket,
                          std::stop_token stop) {
    session.reset(WinHttpOpen(L"FW3 Transfer", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, WINHTTP_FLAG_ASYNC));
    if (!session || !WinHttpSetTimeouts(session.get(), 5000, 5000, 8000, 8000)) return L"HTTPS 초기화 실패";
    server.reset(WinHttpConnect(session.get(), std::wstring(hostname).c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0));
    if (!server) return L"Cloudflare 주소 연결 실패";
    AsyncHttp request;
    request.handle.reset(WinHttpOpenRequest(server.get(), L"GET", widePath, nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE));
    if (!request.handle) return L"Cloudflare 터널 요청을 열 수 없습니다.";
    const auto handle = request.handle.get();
    DWORD_PTR context = reinterpret_cast<DWORD_PTR>(&request);
    if (!WinHttpSetOption(handle, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context)) ||
        !WinHttpSetOption(handle, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0) ||
        !request.watch()) return L"Cloudflare 터널 요청을 준비할 수 없습니다.";
    std::stop_callback cancel(stop, [&] { request.cancel(); });
    if (stop.stop_requested() ||
        (!WinHttpSendRequest(handle, nullptr, 0, nullptr, 0, 0, context) && GetLastError() != ERROR_IO_PENDING) ||
        !request.wait(request.written.get(), 15000) ||
        (!WinHttpReceiveResponse(handle, nullptr) && GetLastError() != ERROR_IO_PENDING) ||
        !request.wait(request.read.get(), 10000)) return L"Cloudflare 터널 응답 없음";
    DWORD httpStatus{}, statusSize = sizeof(httpStatus);
    if (!WinHttpQueryHeaders(handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &httpStatus, &statusSize, WINHTTP_NO_HEADER_INDEX))
        return L"Cloudflare 터널 응답을 읽을 수 없습니다. (" + std::to_wstring(GetLastError()) + L")";
    if (httpStatus != 101)
        return L"Cloudflare 터널이 연결을 수락하지 않았습니다. (HTTP " + std::to_wstring(httpStatus) + L")";
    websocket.handle.reset(WinHttpWebSocketCompleteUpgrade(handle, reinterpret_cast<DWORD_PTR>(&websocket)));
    if (!websocket.handle) return L"Cloudflare WebSocket 연결 실패 (" + std::to_wstring(GetLastError()) + L")";
    if (!websocket.watch()) return L"Cloudflare WebSocket 알림 등록 실패 (" + std::to_wstring(GetLastError()) + L")";
    return {};
}

} // namespace

bool valid_host(std::wstring_view host) {
    if (host.size() > 253 || host.find(L'.') == host.npos) return false;
    while (!host.empty()) {
        const auto dot = host.find(L'.');
        const auto label = host.substr(0, dot);
        if (label.empty() || label.size() > 63 || label.front() == L'-' || label.back() == L'-' ||
            !std::ranges::all_of(label, [](wchar_t c) {
                return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
                       (c >= L'0' && c <= L'9') || c == L'-';
            })) return false;
        if (dot == host.npos) return true;
        host.remove_prefix(dot + 1);
    }
    return false;
}

void save_cloudflare_configuration(const std::filesystem::path& directory, std::wstring_view contents, bool enableOnStartup) {
    std::wistringstream input{std::wstring(contents)};
    std::wstring version, host, token, trailing;
    if (!std::getline(input, version) || version != L"FW3-CLOUDFLARE/1" ||
        !std::getline(input, host) || !valid_host(host) ||
        !std::getline(input, token) || token.size() < 32 || token.size() > 4096 ||
        !std::ranges::all_of(token, [](wchar_t c) {
            return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
                   (c >= L'0' && c <= L'9') || c == L'+' || c == L'/' || c == L'=' || c == L'-' || c == L'_';
        }) || std::getline(input, trailing))
        throw Error{L"Cloudflare 호스트 이름과 터널 토큰이 들어 있는 연결 파일을 선택하세요."};
    write_durable_setting(directory / L"cloudflare-token.txt", utf8(token));
    write_durable_setting(directory / L"cloudflare-host.txt", utf8(host));
    if (enableOnStartup) write_durable_setting(directory / L"managed-relay-enabled", "1");
}

SOCKET connect(std::wstring_view hostname, std::stop_token stop) {
    Http session(nullptr, WinHttpCloseHandle), server(nullptr, WinHttpCloseHandle);
    auto websocket = std::make_unique<AsyncHttp>();
    if (auto error = http_upgrade(hostname, session, server, *websocket, stop); !error.empty())
        throw Error{error, !stop.stop_requested()};
    Tcp listener, local, remote;
    auto address = loopback(0);
    listener.socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    local.socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    int size = sizeof(address);
    if (listener.socket == INVALID_SOCKET || local.socket == INVALID_SOCKET ||
        bind(listener.socket, reinterpret_cast<const sockaddr*>(&address), size) ||
        listen(listener.socket, 1) || getsockname(listener.socket, reinterpret_cast<sockaddr*>(&address), &size) ||
        ::connect(local.socket, reinterpret_cast<const sockaddr*>(&address), size))
        throw Error{L"터널 연결을 준비할 수 없습니다.", true};
    remote.socket = accept(listener.socket, nullptr, nullptr);
    sockaddr_in peer{}, actual{};
    if (remote.socket == INVALID_SOCKET || getpeername(remote.socket, reinterpret_cast<sockaddr*>(&peer), &size) ||
        getsockname(local.socket, reinterpret_cast<sockaddr*>(&actual), &size) || peer.sin_port != actual.sin_port)
        throw Error{L"터널 연결을 준비할 수 없습니다.", true};
    low_latency(remote.socket);
    low_latency(local.socket);
    websocket->socket = remote.socket;
    std::thread([session = std::move(session), server = std::move(server), websocket = std::move(websocket),
                 remote = std::move(remote), stop]() mutable {
        std::array<char, 32 * 1024> sendBytes{}, receiveBytes{};
        const auto handle = websocket->handle.get();
        const auto close = [&] { websocket->cancel(); };
        {
            std::stop_callback cancel(stop, close);
            try {
                std::jthread transmit([&] {
                    while (WaitForSingleObject(websocket->stopped.get(), 0) == WAIT_TIMEOUT) {
                        const int count = recv(remote.socket, sendBytes.data(), static_cast<int>(sendBytes.size()), 0);
                        if (count <= 0) break;
                        const auto result = WinHttpWebSocketSend(handle, WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE,
                                                                 sendBytes.data(), static_cast<DWORD>(count));
                        if ((result != NO_ERROR && result != ERROR_IO_PENDING) || !websocket->wait(websocket->written.get()))
                            break;
                    }
                    close();
                });
                while (WaitForSingleObject(websocket->stopped.get(), 0) == WAIT_TIMEOUT) {
                    const auto result = WinHttpWebSocketReceive(handle, receiveBytes.data(), static_cast<DWORD>(receiveBytes.size()),
                                                               nullptr, nullptr);
                    if ((result != NO_ERROR && result != ERROR_IO_PENDING) || !websocket->wait(websocket->read.get())) break;
                    const auto [count, type] = websocket->received;
                    if (count > receiveBytes.size() || (type != WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE &&
                         type != WINHTTP_WEB_SOCKET_BINARY_FRAGMENT_BUFFER_TYPE) ||
                        !write(remote.socket, std::span(receiveBytes).first(count))) break;
                }
                close();
            } catch (const std::system_error&) {
                close();
            }
        }
        websocket.reset();
    }).detach();
    return local.release();
}

void serve(unsigned relayPort, std::stop_token stop, const std::function<void()>& ready) {
    Tcp listener;
    listener.socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    const auto address = loopback(originPort);
    const BOOL exclusive = TRUE;
    if (listener.socket == INVALID_SOCKET ||
        setsockopt(listener.socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) ||
        bind(listener.socket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) ||
        listen(listener.socket, SOMAXCONN)) throw Error{L"Cloudflare 터널의 로컬 포트를 열 수 없습니다."};
    StopEvent cancelled(stop);
    const std::unique_ptr<void, decltype(&WSACloseEvent)> incoming(WSACreateEvent(), WSACloseEvent);
    const Handle finished(CreateEventW(nullptr, FALSE, FALSE, nullptr), CloseHandle);
    if (!cancelled || !incoming || !finished || WSAEventSelect(listener.socket, incoming.get(), FD_ACCEPT))
        throw Error{L"Cloudflare 터널의 수신 대기를 설정할 수 없습니다."};
    if (ready) ready();
    struct Worker {
        std::shared_ptr<std::atomic_bool> done;
        std::jthread task;
    };
    std::list<Worker> workers;
    const HANDLE events[]{cancelled.get(), finished.get(), incoming.get()};
    while (!stop.stop_requested()) {
        const auto event = WaitForMultipleObjects(3, events, FALSE, INFINITE);
        if (event == WAIT_OBJECT_0 || stop.stop_requested()) break;
        if (event != WAIT_OBJECT_0 + 1 && event != WAIT_OBJECT_0 + 2)
            throw Error{L"Cloudflare 터널의 수신 대기에 실패했습니다."};
        workers.remove_if([](const auto& worker) { return worker.done->load(); });
        if (event == WAIT_OBJECT_0 + 1) continue;
        WSANETWORKEVENTS network{};
        if (WSAEnumNetworkEvents(listener.socket, incoming.get(), &network))
            throw Error{L"Cloudflare 터널의 수신 이벤트를 읽을 수 없습니다."};
        Tcp connection;
        connection.socket = accept(listener.socket, nullptr, nullptr);
        if (connection.socket == INVALID_SOCKET || workers.size() >= 128) continue;
        u_long blocking = 0;
        if (WSAEventSelect(connection.socket, nullptr, 0) || ioctlsocket(connection.socket, FIONBIO, &blocking))
            continue;
        auto done = std::make_shared<std::atomic_bool>(false);
        workers.push_back({done, std::jthread([connection = std::move(connection), relayPort, done,
                                              wake = finished.get()](std::stop_token workerStop) {
            try { bridge(connection.socket, relayPort, workerStop); }
            catch (...) { /* An interrupted connection must not stop the origin listener. */ }
            done->store(true);
            SetEvent(wake);
        })});
    }
    for (auto& worker : workers) worker.task.request_stop();
}

void run_cloudflare(const std::filesystem::path& directory, std::stop_token stop,
                    const std::function<void(std::wstring)>& ready) {
    std::ifstream config(directory / L"cloudflare-host.txt", std::ios::binary);
    std::string line;
    std::getline(config, line);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const auto host = wide(line);
    const bool quick = host == L"quick";
    const auto binary = directory / L"cloudflared.exe";
    const auto token = directory / L"cloudflare-token.txt";
    const auto logPath = directory / L"cloudflare.log";
    if ((!quick && (!valid_host(host) || !std::filesystem::is_regular_file(token))) ||
        !std::filesystem::is_regular_file(binary))
        throw Error{L"Cloudflare 중계 연결 파일 또는 cloudflared가 없습니다."};
    StopEvent cancelled(stop);
    if (!cancelled) throw Error{L"Cloudflare 터널의 종료 이벤트를 만들 수 없습니다."};
    while (!stop.stop_requested()) {
        std::error_code ignored;
        std::filesystem::remove(logPath, ignored);
        std::wstring args = L"\"" + binary.wstring() + L"\" tunnel --no-autoupdate --protocol http2 --logfile \"" +
            logPath.wstring() + L"\"";
        args += quick ? L" --url http://127.0.0.1:" + std::to_wstring(originPort) :
                        L" run --token-file \"" + token.wstring() + L"\"";
        Handle job(CreateJobObjectW(nullptr, nullptr), CloseHandle);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!job || !SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
            throw Error{L"Cloudflare 터널 프로세스를 준비할 수 없습니다."};
        STARTUPINFOW startup{sizeof(startup)};
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(binary.c_str(), args.data(), nullptr, nullptr, FALSE,
            CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, directory.c_str(), &startup, &process))
            throw Error{L"cloudflared를 실행할 수 없습니다."};
        Handle running(process.hProcess, CloseHandle), thread(process.hThread, CloseHandle);
        if (!AssignProcessToJobObject(job.get(), running.get()) || ResumeThread(thread.get()) == static_cast<DWORD>(-1)) {
            TerminateProcess(running.get(), 1);
            throw Error{L"Cloudflare 터널 프로세스를 시작할 수 없습니다."};
        }
        std::wstring endpoint = quick ? L"" : host;
        bool announced{};
        const auto deadline = std::chrono::steady_clock::now() + 45s;
        const HANDLE events[]{cancelled.get(), running.get()};
        while (WaitForMultipleObjects(2, events, FALSE, announced ? INFINITE : 200) == WAIT_TIMEOUT) {
            if (std::chrono::steady_clock::now() > deadline) break;
            std::ifstream log(logPath, std::ios::binary);
            bool registered{};
            while (std::getline(log, line)) {
                if (quick && endpoint.empty()) {
                    const auto beginning = line.find("https://");
                    if (beginning != line.npos) {
                        const auto suffix = line.find(".trycloudflare.com", beginning + 8);
                        if (suffix != line.npos) {
                            const auto name = wide(line.substr(beginning + 8, suffix + 18 - beginning - 8));
                            if (valid_host(name)) endpoint = name;
                        }
                    }
                }
                registered = registered || line.find("Registered tunnel connection") != line.npos;
            }
            if (registered && !endpoint.empty()) {
                ready(std::wstring(endpointPrefix) + endpoint);
                announced = true;
            }
        }
        job.reset();
        WaitForSingleObject(running.get(), 5000);
        if (announced) ready({});
        WaitForSingleObject(cancelled.get(), 5000);
    }
}
}
