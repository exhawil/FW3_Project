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
#include <condition_variable>
#include <cstring>
#include <fstream>
#include <list>
#include <memory>
#include <mutex>
#include <span>
#include <thread>

namespace fw3::transfer::web_relay {
namespace {
using namespace std::chrono_literals;
constexpr std::string_view path = "/fw3-relay";
constexpr wchar_t widePath[] = L"/fw3-relay";
constexpr size_t frameLimit = 1024 * 1024;
constexpr wchar_t connectorAsset[] = L"/cloudflare/cloudflared/releases/download/2026.12.0/cloudflared-windows-amd64.exe";
constexpr std::uint64_t connectorSize = 55'584'112;
constexpr std::string_view connectorSha256 = "d0e5ea55d46d0d28e5b55029f5a960b08751594634eb75e43652aeeb0082bcba";
constexpr wchar_t cloudflareTokenFile[] = L"cloudflare-token.txt";
constexpr std::string_view tokenHeader = "FW3-CLOUDFLARE-TOKEN/1\n";
constexpr size_t maximumTokenLength = 4096;
constexpr size_t maximumProtectedTokenBytes = maximumTokenLength * sizeof(wchar_t) + 4096;

using Tcp = tunnel::Connection;
using Http = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;

bool valid_token(std::wstring_view token) {
    return token.size() >= 32 && token.size() <= maximumTokenLength && std::ranges::all_of(token, [](wchar_t c) {
        return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
               (c >= L'0' && c <= L'9') || c == L'+' || c == L'/' || c == L'=' || c == L'-' || c == L'_';
    });
}

Handle open_token(const std::filesystem::path& directory) {
    const auto storedPath = directory / cloudflareTokenFile;
    const auto raw = CreateFileW(storedPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                                 OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (raw == INVALID_HANDLE_VALUE) return Handle(nullptr, CloseHandle);
    Handle file(raw, CloseHandle);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file.get(), &info) || info.nNumberOfLinks != 1 ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
        return Handle(nullptr, CloseHandle);
    return file;
}

bool read_token_header(HANDLE file) {
    std::array<char, tokenHeader.size()> header;
    DWORD count{};
    return ReadFile(file, header.data(), static_cast<DWORD>(header.size()), &count, nullptr) &&
           count == header.size() && std::string_view(header.data(), count) == tokenHeader;
}

struct TokenSecret {
    DATA_BLOB data{};
    TokenSecret() = default;
    TokenSecret(const TokenSecret&) = delete;
    TokenSecret& operator=(const TokenSecret&) = delete;
    ~TokenSecret() {
        if (data.pbData) {
            SecureZeroMemory(data.pbData, data.cbData);
            LocalFree(data.pbData);
        }
    }
};

void read_cloudflare_token(const std::filesystem::path& directory, TokenSecret& secret) {
    const auto file = open_token(directory);
    std::array<char, maximumProtectedTokenBytes> bytes;
    DWORD count{};
    if (!file || !read_token_header(file.get()) ||
        !ReadFile(file.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr) ||
        !count || count == bytes.size())
        throw Error{L"외부 접속 설정에서 Cloudflare 터널 토큰을 다시 저장하세요."};
    DATA_BLOB encrypted{count, reinterpret_cast<BYTE*>(bytes.data())};
    if (!CryptUnprotectData(&encrypted, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &secret.data))
        throw Error{L"현재 Windows 계정에서 Cloudflare 토큰을 열 수 없습니다. 토큰을 다시 저장하세요."};
    if (!secret.data.pbData || !secret.data.cbData || secret.data.cbData % sizeof(wchar_t) ||
        !valid_token({reinterpret_cast<const wchar_t*>(secret.data.pbData), secret.data.cbData / sizeof(wchar_t)}))
        throw Error{L"저장된 Cloudflare 토큰이 올바르지 않습니다. 토큰을 다시 저장하세요."};
}

class ConnectorEnvironment {
public:
    explicit ConnectorEnvironment(const std::filesystem::path& directory) {
        TokenSecret secret;
        read_cloudflare_token(directory, secret);
        const std::wstring_view token(reinterpret_cast<const wchar_t*>(secret.data.pbData),
                                      secret.data.cbData / sizeof(wchar_t));
        constexpr std::wstring_view tokenVariable = L"TUNNEL_TOKEN=";
        constexpr std::wstring_view tokenFileVariable = L"TUNNEL_TOKEN_FILE=";
        const std::unique_ptr<wchar_t, decltype(&FreeEnvironmentStringsW)> parent(GetEnvironmentStringsW(),
                                                                                    FreeEnvironmentStringsW);
        if (!parent) throw Error{L"Cloudflare 터널 실행 환경을 준비할 수 없습니다."};
        const auto compare = [](std::wstring_view a, std::wstring_view b) {
            return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE);
        };
        std::vector<std::wstring_view> entries;
        size_t length = tokenVariable.size() + token.size() + 2;
        for (auto entry = parent.get(); *entry;) {
            const std::wstring_view text(entry);
            entry += text.size() + 1;
            if (compare(text.substr(0, tokenVariable.size()), tokenVariable) == CSTR_EQUAL ||
                compare(text.substr(0, tokenFileVariable.size()), tokenFileVariable) == CSTR_EQUAL) continue;
            entries.push_back(text);
            length += text.size() + 1;
        }
        entries.push_back(tokenVariable);
        const auto name = [](std::wstring_view entry) { return entry.substr(0, entry.find(L'=', 1)); };
        std::ranges::sort(entries, [&](auto a, auto b) { return compare(name(a), name(b)) == CSTR_LESS_THAN; });
        block_.reserve(length);
        for (const auto entry : entries) {
            block_.insert(block_.end(), entry.begin(), entry.end());
            if (entry == tokenVariable) block_.insert(block_.end(), token.begin(), token.end());
            block_.push_back(L'\0');
        }
        block_.push_back(L'\0');
    }
    ConnectorEnvironment(const ConnectorEnvironment&) = delete;
    ConnectorEnvironment& operator=(const ConnectorEnvironment&) = delete;
    ~ConnectorEnvironment() { SecureZeroMemory(block_.data(), block_.size() * sizeof(wchar_t)); }
    wchar_t* data() { return block_.data(); }

private:
    std::vector<wchar_t> block_;
};

Handle verified_connector(const std::filesystem::path& binary, std::stop_token stop) {
    const auto raw = CreateFileW(binary.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (raw == INVALID_HANDLE_VALUE) return Handle(nullptr, CloseHandle);
    Handle file(raw, CloseHandle);
    try {
        const auto digest = file_sha256_handle(file.get(), connectorSize, stop);
        constexpr char hex[] = "0123456789abcdef";
        for (size_t index = 0; index < digest.size(); ++index) {
            const auto byte = static_cast<unsigned char>(digest[index]);
            if (connectorSha256[index * 2] != hex[byte >> 4] || connectorSha256[index * 2 + 1] != hex[byte & 15])
                return Handle(nullptr, CloseHandle);
        }
    } catch (const Error&) {
        if (stop.stop_requested()) throw;
        return Handle(nullptr, CloseHandle);
    }
    return file;
}

std::wstring connector_path(HANDLE file) {
    std::wstring resolved(512, L'\0');
    auto length = GetFinalPathNameByHandleW(file, resolved.data(), static_cast<DWORD>(resolved.size()), FILE_NAME_NORMALIZED);
    if (length >= resolved.size()) {
        resolved.resize(static_cast<size_t>(length) + 1);
        length = GetFinalPathNameByHandleW(file, resolved.data(), static_cast<DWORD>(resolved.size()), FILE_NAME_NORMALIZED);
    }
    if (!length || length >= resolved.size()) throw Error{L"검증된 Cloudflare 도구 경로를 확인할 수 없습니다."};
    resolved.resize(length);
    return resolved;
}

void clear_connector_log(const std::filesystem::path& logPath) {
    if (!DeleteFileW(logPath.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND)
        throw Error{L"이전 Cloudflare 로그를 정리할 수 없습니다."};
}

class ConnectorStartupLog {
public:
    bool registered(const std::filesystem::path& logPath) {
        if (!file_) {
            const auto raw = CreateFileW(logPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                         nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (raw == INVALID_HANDLE_VALUE) return false;
            file_.reset(raw);
            BY_HANDLE_FILE_INFORMATION info{};
            if (GetFileType(raw) != FILE_TYPE_DISK || !GetFileInformationByHandle(raw, &info) ||
                info.nNumberOfLinks != 1 || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
                throw Error{L"Cloudflare 로그가 일반 파일이 아닙니다."};
        }
        DWORD count{};
        if (!ReadFile(file_.get(), buffer_.data() + tail_, readSize, &count, nullptr)) {
            if (GetLastError() == ERROR_HANDLE_EOF) return false;
            throw Error{L"Cloudflare 로그를 읽을 수 없습니다."};
        }
        if (!count) return false;
        const std::string_view bytes(buffer_.data(), tail_ + count);
        if (bytes.find(marker) != bytes.npos) {
            file_.reset();
            return true;
        }
        tail_ = std::min(bytes.size(), marker.size() - 1);
        std::memmove(buffer_.data(), bytes.data() + bytes.size() - tail_, tail_);
        return false;
    }

private:
    static constexpr std::string_view marker = "Registered tunnel connection";
    static constexpr DWORD readSize = 64 * 1024;
    Handle file_{nullptr, CloseHandle};
    std::array<char, readSize + marker.size() - 1> buffer_;
    size_t tail_{};
};

class ClientBridges {
public:
    ~ClientBridges() { stop(); }

    template<class Function>
    void start(Function function) {
        auto work = std::make_unique<Work<Function>>(*this, std::move(function));
        std::lock_guard lock(mutex_);
        if (stopping_) throw Error{L"Cloudflare 연결이 종료 중입니다.", true};
        const auto active = workers_.emplace(workers_.end());
        work->active = active;
        auto* context = work.release();
        if (!TrySubmitThreadpoolCallback(Work<Function>::run, context, nullptr)) {
            work.reset(context);
            workers_.erase(active);
            throw Error{L"Cloudflare 연결 작업을 시작할 수 없습니다.", true};
        }
    }

    void stop() {
        std::unique_lock lock(mutex_);
        stopping_ = true;
        for (auto& worker : workers_) worker.request_stop();
        drained_.wait(lock, [&] { return workers_.empty(); });
    }

private:
    using Workers = std::list<std::stop_source>;

    template<class Function>
    struct Work {
        ClientBridges& owner;
        Function function;
        Workers::iterator active;

        static void CALLBACK run(PTP_CALLBACK_INSTANCE callback, void* context) noexcept {
            CallbackMayRunLong(callback);
            std::unique_ptr<Work> work(static_cast<Work*>(context));
            const auto active = work->active;
            auto& owner = work->owner;
            try { work->function(active->get_token()); }
            catch (...) { /* One bridge must not stop other connections. */ }
            work.reset();
            std::lock_guard lock(owner.mutex_);
            owner.workers_.erase(active);
            if (owner.workers_.empty()) owner.drained_.notify_all();
        }
    };
    std::mutex mutex_;
    std::condition_variable drained_;
    Workers workers_;
    bool stopping_{};
};

ClientBridges& client_bridges() {
    static ClientBridges bridges;
    return bridges;
}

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
    constexpr size_t headerLimit = 8192;
    constexpr size_t chunkSize = 2048;
    std::string request;
    constexpr DWORD readTimeout = 1000;
    if (setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&readTimeout), sizeof(readTimeout)))
        return false;
    request.reserve(chunkSize);
    for (;;) {
        const auto size = request.size();
        if (size == headerLimit || Clock::now() >= deadline) return false;
        const auto available = std::min(chunkSize, headerLimit - size);
        request.resize(size + available);
        // Consume the HTTP header only; a WebSocket frame can already follow it in the socket.
        const auto peek = recv(socket, request.data() + size, static_cast<int>(available), MSG_PEEK);
        if (peek <= 0) return false;
        request.resize(size + static_cast<size_t>(peek));
        const auto end = request.find("\r\n\r\n", size > 3 ? size - 3 : 0);
        if (end != request.npos) request.resize(end + 4);
        if (!read(socket, {request.data() + size, request.size() - size})) return false;
        if (end != request.npos) break;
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

bool has_cloudflare_token(const std::filesystem::path& directory) {
    const auto file = open_token(directory);
    char encrypted{};
    DWORD count{};
    return file && read_token_header(file.get()) && ReadFile(file.get(), &encrypted, 1, &count, nullptr) && count == 1;
}

void save_cloudflare_settings(const std::filesystem::path& directory, std::wstring_view host, std::wstring_view token) {
    if (!valid_host(host)) throw Error{L"Cloudflare 주소는 도메인 이름만 입력하세요."};
    if (token.empty()) {
        TokenSecret stored;
        read_cloudflare_token(directory, stored);
    } else {
        if (!valid_token(token)) throw Error{L"Cloudflare 터널 토큰을 확인하세요."};
        DATA_BLOB clear{static_cast<DWORD>(token.size() * sizeof(wchar_t)),
                        reinterpret_cast<BYTE*>(const_cast<wchar_t*>(token.data()))}, encrypted{};
        if (!CryptProtectData(&clear, L"FW3 Transfer Cloudflare", nullptr, nullptr, nullptr,
                              CRYPTPROTECT_UI_FORBIDDEN, &encrypted))
            throw Error{L"Cloudflare 터널 토큰을 Windows 계정에 저장할 수 없습니다."};
        const std::unique_ptr<void, decltype(&LocalFree)> release(encrypted.pbData, LocalFree);
        std::string contents(tokenHeader);
        contents.append(reinterpret_cast<const char*>(encrypted.pbData), encrypted.cbData);
        write_durable_setting(directory / cloudflareTokenFile, contents, true);
    }
    write_durable_setting(directory / L"cloudflare-host.txt", utf8(host));
}

void save_cloudflare_configuration(const std::filesystem::path& directory, std::wstring_view contents, bool enableOnStartup) {
    const auto line = [&] {
        const auto end = contents.find(L'\n');
        auto value = contents.substr(0, end);
        contents.remove_prefix(end == contents.npos ? contents.size() : end + 1);
        if (value.ends_with(L'\r')) value.remove_suffix(1);
        return value;
    };
    const auto version = line();
    const auto host = line();
    const auto token = line();
    if (version != L"FW3-CLOUDFLARE/1" || host.empty() || token.empty() || !contents.empty())
        throw Error{L"Cloudflare 호스트 이름과 터널 토큰이 들어 있는 연결 파일을 선택하세요."};
    save_cloudflare_settings(directory, host, token);
    if (enableOnStartup) write_durable_setting(directory / L"managed-relay-enabled", "1");
}

void install_cloudflare_connector(const std::filesystem::path& directory, std::stop_token stop) {
    const auto target = directory / L"cloudflared.exe";
    const auto cancelled = [&] {
        if (stop.stop_requested()) throw Error{L"Cloudflare 도구 설치를 중지했습니다.", false, true};
    };
    cancelled();
    if (verified_connector(target, stop)) return;
    Http session(WinHttpOpen(L"FW3 Transfer", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                             WINHTTP_NO_PROXY_BYPASS, 0), WinHttpCloseHandle);
    if (!session || !WinHttpSetTimeouts(session.get(), 5000, 5000, 5000, 5000))
        throw Error{L"Cloudflare 도구 다운로드를 준비할 수 없습니다."};
    Http server(WinHttpConnect(session.get(), L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0), WinHttpCloseHandle);
    Http request(server ? WinHttpOpenRequest(server.get(), L"GET", connectorAsset, nullptr, WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr,
                 WinHttpCloseHandle);
    DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    if (!request || !WinHttpSetOption(request.get(), WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof(redirect)) ||
        !WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.get(), nullptr))
        throw Error{L"Cloudflare 도구 다운로드 서버에 연결할 수 없습니다."};
    DWORD status{}, statusSize = sizeof(status);
    if (!WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX) || status != 200)
        throw Error{L"Cloudflare 도구 다운로드에 실패했습니다."};
    cancelled();
    std::filesystem::create_directories(directory);
    wchar_t temporary[MAX_PATH]{};
    if (!GetTempFileNameW(directory.c_str(), L"cfw", 0, temporary))
        throw Error{L"Cloudflare 도구 임시 파일을 만들 수 없습니다."};
    struct TemporaryFile {
        const wchar_t* path;
        ~TemporaryFile() { DeleteFileW(path); }
    } cleanup{temporary};
    std::ofstream output(std::filesystem::path(temporary), std::ios::binary | std::ios::trunc);
    if (!output) throw Error{L"Cloudflare 도구 임시 파일을 열 수 없습니다."};
    std::array<char, 64 * 1024> buffer;
    std::uint64_t bytes{};
    for (;;) {
        cancelled();
        DWORD count{};
        if (!WinHttpReadData(request.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &count))
            throw Error{L"Cloudflare 도구 다운로드가 중단되었습니다."};
        if (!count) break;
        bytes += count;
        if (bytes > connectorSize || !output.write(buffer.data(), count))
            throw Error{L"Cloudflare 도구 다운로드 파일을 저장할 수 없습니다."};
    }
    output.close();
    if (!output || bytes != connectorSize) throw Error{L"Cloudflare 도구 다운로드 파일의 크기가 다릅니다."};
    if (!verified_connector(temporary, stop)) throw Error{L"Cloudflare 도구의 SHA-256 검증에 실패했습니다."};
    cancelled();
    if (!MoveFileExW(temporary, target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) &&
        !verified_connector(target, stop))
        throw Error{L"검증된 Cloudflare 도구를 설치할 수 없습니다."};
}

SOCKET connect(std::wstring_view hostname, std::stop_token stop) {
    auto network = std::make_unique<Network>();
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
    client_bridges().start([network = std::move(network), session = std::move(session), server = std::move(server),
                            websocket = std::move(websocket), remote = std::move(remote), stop]
                           (std::stop_token workerStop) mutable {
        std::array<char, 32 * 1024> sendBytes{}, receiveBytes{};
        const auto handle = websocket->handle.get();
        const auto close = [&] { websocket->cancel(); };
        {
            std::stop_callback cancel(stop, close);
            std::stop_callback shutdown(workerStop, close);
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
        closesocket(remote.release());
        network.reset();
    });
    return local.release();
}

void stop_client_bridges() { client_bridges().stop(); }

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
    const auto binary = directory / L"cloudflared.exe";
    const auto logPath = directory / L"cloudflare.log";
    if (!valid_host(host) || !std::filesystem::is_regular_file(binary))
        throw Error{L"Cloudflare 중계 연결 파일 또는 cloudflared가 없습니다."};
    StopEvent cancelled(stop);
    if (!cancelled) throw Error{L"Cloudflare 터널의 종료 이벤트를 만들 수 없습니다."};
    while (!stop.stop_requested()) {
        auto verified = verified_connector(binary, stop);
        if (!verified) throw Error{L"Cloudflare 도구를 검증하지 못했습니다. 연결 도구에서 다시 설치하세요."};
        if (stop.stop_requested()) return;
        const auto executable = connector_path(verified.get());
        clear_connector_log(logPath);
        std::wstring args = L"\"" + executable + L"\" tunnel --no-autoupdate --protocol http2 --logfile \"" +
            logPath.wstring() + L"\" --loglevel info run";
        Handle job(CreateJobObjectW(nullptr, nullptr), CloseHandle);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!job || !SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
            throw Error{L"Cloudflare 터널 프로세스를 준비할 수 없습니다."};
        STARTUPINFOW startup{sizeof(startup)};
        PROCESS_INFORMATION process{};
        {
            ConnectorEnvironment environment(directory);
            if (!CreateProcessW(executable.c_str(), args.data(), nullptr, nullptr, FALSE,
                CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT, environment.data(),
                directory.c_str(), &startup, &process))
                throw Error{L"cloudflared를 실행할 수 없습니다."};
        }
        Handle running(process.hProcess, CloseHandle), thread(process.hThread, CloseHandle);
        if (!AssignProcessToJobObject(job.get(), running.get()) || ResumeThread(thread.get()) == static_cast<DWORD>(-1)) {
            TerminateProcess(running.get(), 1);
            throw Error{L"Cloudflare 터널 프로세스를 시작할 수 없습니다."};
        }
        verified.reset();
        ConnectorStartupLog log;
        bool announced{};
        const auto deadline = std::chrono::steady_clock::now() + 45s;
        const HANDLE events[]{cancelled.get(), running.get()};
        while (WaitForMultipleObjects(2, events, FALSE, announced ? INFINITE : 200) == WAIT_TIMEOUT) {
            if (std::chrono::steady_clock::now() > deadline) break;
            if (log.registered(logPath)) {
                ready(std::wstring(endpointPrefix) + host);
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
