#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <bcrypt.h>
#include <dpapi.h>
#include <mstcpip.h>
#include <mswsock.h>
#include <shlobj.h>

#include "transfer.hpp"
#include "../FW3 UI_Core/Fw3Cli.hpp"
#include "../FW3 Compress/src/image_protocol.h"
#include "folder_offsets.hpp"
#include "folder_sync.hpp"
#include "remote_channel.hpp"
#include "remote_gamepad.hpp"
#include "remote_clipboard.hpp"
#include "remote_screen_protocol.hpp"
#include "remote_tls.hpp"
#include "wait_stop.hpp"
#include "remote_video_lane_win.hpp"
#include "remote_incoming_frames.hpp"
#include "remote_input_queue.hpp"
#include "relay_client.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <chrono>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <mutex>
#include <cstring>
#include <memory>
#include <span>
#include <ranges>
#include <set>
#include <thread>
#include <semaphore>
#include <unordered_map>

#include "presence_protocol.hpp"
#include "Updates/notice.hpp"

namespace fw3::transfer {
fs::path extended_path(const fs::path& path) {
    const auto normalized = path.lexically_normal().make_preferred().native();
    if (normalized.starts_with(LR"(\\?\)") || normalized.starts_with(LR"(\\.\)")) return normalized;
    if (normalized.starts_with(LR"(\\)")) return LR"(\\?\UNC\)" + normalized.substr(2);
    return LR"(\\?\)" + normalized;
}

namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using Bytes = std::span<char>;
using Data = std::span<const char>;
using presence::deviceProbe;
constexpr std::string_view wifiDirectOffer = "FW3Transfer/3W";
constexpr std::string_view wifiDirectMember = "FW3Transfer/3M";

bool is_wifi_direct_offer(std::string_view wire) {
    return wire.starts_with(wifiDirectOffer) || wire.starts_with(wifiDirectMember);
}
using presence::deviceBye;
using presence::versionHello;
using presence::versionReply;
constexpr std::string_view plannedFile = "FW3FILE4";
constexpr std::string_view plannedTree = "FW3TREE4";
constexpr std::string_view planSignature = "FW3PLAN2";
constexpr std::string_view controlSignature = "FW3CTRL2";
using Session = std::array<char, 16>;
constexpr size_t maximumManifestBytes = 64 * 1024 * 1024;
constexpr size_t maximumTreeItems = 250000;
constexpr auto stalled = 20s;
constexpr auto approvalTime = 90s;
constexpr auto resumeTime = 10min;
constexpr size_t blockSize = 1024 * 1024;
constexpr size_t maximumNameBytes = 1020;
using Digest = std::array<char, 32>;
constexpr size_t deviceIdSize = Digest{}.size() * 2;

[[noreturn]] void fail(const wchar_t* message) { throw Error{message}; }
[[noreturn]] void system_error(const wchar_t* message, DWORD code) {
    throw Error{std::wstring(message) + L" (" + std::to_wstring(code) + L")"};
}
void check_stop(std::stop_token stop) {
    if (stop.stop_requested()) fail(L"전송이 취소되었습니다. 같은 파일을 다시 보내면 이어받습니다.");
}

struct Socket {
    SOCKET value = INVALID_SOCKET;
    explicit Socket(int type, int family = AF_INET) : value(socket(family, type, 0)) {
        if (value == INVALID_SOCKET) system_error(L"소켓을 열 수 없습니다.", WSAGetLastError());
    }
    explicit Socket(SOCKET accepted) : value(accepted) {}
    Socket(Socket&& other) noexcept : value(std::exchange(other.value, INVALID_SOCKET)) {}
    ~Socket() { if (value != INVALID_SOCKET) closesocket(value); }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    operator SOCKET() const { return value; }
};

struct File {
    HANDLE value;
    explicit File(HANDLE handle) : value(handle) {}
    ~File() { close(); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    operator HANDLE() const { return value; }
    void close() {
        if (value != INVALID_HANDLE_VALUE) CloseHandle(value);
        value = INVALID_HANDLE_VALUE;
    }
};

sockaddr_in endpoint(ULONG address, unsigned short service = port) {
    sockaddr_in result{};
    result.sin_family = AF_INET;
    result.sin_addr.s_addr = address;
    result.sin_port = htons(service);
    return result;
}
std::wstring address_text(const sockaddr_in& address) {
    wchar_t buffer[INET_ADDRSTRLEN]{};
    InetNtopW(AF_INET, &address.sin_addr, buffer, static_cast<DWORD>(std::size(buffer)));
    return buffer;
}
std::wstring computer_name() {
    wchar_t buffer[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD length = static_cast<DWORD>(std::size(buffer));
    return GetComputerNameW(buffer, &length) ? std::wstring(buffer, length) : L"Windows PC";
}
void nonblocking(SOCKET socket) {
    u_long enabled = 1;
    if (ioctlsocket(socket, FIONBIO, &enabled) != 0)
        system_error(L"소켓을 설정할 수 없습니다.", WSAGetLastError());
}
constexpr int transferBuffer = 2 * 1024 * 1024;
void configure_transfer(SOCKET socket) {
    const int buffer = transferBuffer;
    const BOOL noDelay = TRUE;
    setsockopt(socket, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&buffer), sizeof(buffer));
    setsockopt(socket, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&buffer), sizeof(buffer));
    setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));
}
void bind_port(SOCKET socket, unsigned short listenPort = port) {
    const BOOL enabled = TRUE;
    if (setsockopt(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                   reinterpret_cast<const char*>(&enabled), sizeof(enabled)) != 0)
        system_error(L"수신 포트를 설정할 수 없습니다.", WSAGetLastError());
    const auto address = endpoint(INADDR_ANY, listenPort);
    if (bind(socket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
        system_error((L"수신 포트 " + std::to_wstring(listenPort) + L"를 열 수 없습니다.").c_str(), WSAGetLastError());
}

struct SocketEvent {
    WSAEVENT value = WSACreateEvent();
    SocketEvent() {
        if (value == WSA_INVALID_EVENT) system_error(L"네트워크 이벤트를 만들 수 없습니다.", WSAGetLastError());
    }
    ~SocketEvent() { WSACloseEvent(value); }
    SocketEvent(const SocketEvent&) = delete;
    SocketEvent& operator=(const SocketEvent&) = delete;
};

class Incoming {
public:
    Incoming(SOCKET socket, long type) : socket_(socket) {
        if (WSAEventSelect(socket, incoming_.value, type) != 0)
            system_error(L"수신 대기를 설정할 수 없습니다.", WSAGetLastError());
    }
    ~Incoming() { WSAEventSelect(socket_, nullptr, 0); }
    WSAEVENT event() const { return incoming_.value; }
    bool next(std::stop_token stop) { return next_event(stop) != 0; }
    int wait_for_traffic(long events, Clock::time_point deadline, std::stop_token stop,
                         WSAEVENT wake = WSA_INVALID_EVENT) {
        while (!stop.stop_requested()) {
            const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
            if (remaining <= 0ms) break;
            WSANETWORKEVENTS notifications{};
            const auto reason = next_event(stop, wake, static_cast<DWORD>(remaining.count()), &notifications);
            if (reason != 1 || (notifications.lNetworkEvents & events)) return reason;
        }
        return 0;
    }
    int next_event(std::stop_token stop, WSAEVENT wake = WSA_INVALID_EVENT, DWORD timeout = WSA_INFINITE,
                   WSANETWORKEVENTS* notifications = nullptr) {
        // A listener can outlive the per-transfer stop token used for its previous wait.
        WSAResetEvent(cancelled_.value);
        std::stop_callback cancel(stop, [this] { WSASetEvent(cancelled_.value); });
        const WSAEVENT events[]{cancelled_.value, incoming_.value, wake};
        const auto result = WSAWaitForMultipleEvents(wake ? 3 : 2, events, FALSE, timeout, FALSE);
        if (result == WSA_WAIT_EVENT_0 || result == WSA_WAIT_TIMEOUT || stop.stop_requested()) return 0;
        if (result == WSA_WAIT_EVENT_0 + 2) return 2;
        WSANETWORKEVENTS network{};
        if (result == WSA_WAIT_FAILED || WSAEnumNetworkEvents(socket_, incoming_.value, &network) == SOCKET_ERROR)
            system_error(L"네트워크 수신 대기에 실패했습니다.", WSAGetLastError());
        if (notifications) *notifications = network;
        return 1;
    }
private:
    SOCKET socket_;
    SocketEvent incoming_, cancelled_;
};

using Number = std::array<char, 8>;

Number encode_number(std::uint64_t value) {
    Number encoded{};
    for (auto& byte : encoded) {
        byte = static_cast<char>(value & 0xff);
        value >>= 8;
    }
    return encoded;
}
std::uint64_t decode_number(std::string_view encoded) {
    std::uint64_t value = 0;
    for (auto it = encoded.rbegin(); it != encoded.rend(); ++it)
        value = (value << 8) | static_cast<unsigned char>(*it);
    return value;
}

struct StreamTimeout : Error {
    StreamTimeout() : Error{L"상대 PC의 응답 시간이 초과되었습니다.", false, true} {}
};

Clock::duration time_left(Clock::time_point deadline) {
    const auto remaining = deadline - Clock::now();
    if (remaining <= Clock::duration::zero()) throw StreamTimeout{};
    return remaining;
}

// Single owner per direction. A TCP reader and writer can be blocked simultaneously.
// Only arm an overlapped operation after the nonblocking fast path would block.
class SocketOperation {
public:
    DWORD run(SOCKET socket, bool sending, char* data, size_t length, Clock::duration timeout,
              std::stop_token stop) {
        check_stop(stop);
        if (timeout <= 0ms) throw StreamTimeout{};
        if (!completed_) completed_.emplace();
        else WSAResetEvent(completed_->value);
        WSAOVERLAPPED op{};
        op.hEvent = completed_->value;
        WSABUF buffer{static_cast<ULONG>(length), data};
        DWORD size{}, flags{};
        const auto result = sending ? WSASend(socket, &buffer, 1, &size, 0, &op, nullptr)
                                    : WSARecv(socket, &buffer, 1, &size, &flags, &op, nullptr);
        if (result == 0) return size;
        auto error = WSAGetLastError();
        if (error == WSA_IO_PENDING) {
            const auto abort = [&] { CancelIoEx(reinterpret_cast<HANDLE>(socket), &op); };
            std::stop_callback cancel(stop, abort);
            const auto ms = std::chrono::ceil<std::chrono::milliseconds>(timeout).count();
            const auto wait = WaitForSingleObject(op.hEvent, static_cast<DWORD>(std::min<int64_t>(ms, INFINITE - 1)));
            if (wait != WAIT_OBJECT_0) abort();
            // Cancellation can race completion. Retire the operation before releasing
            // either the caller's TLS buffer or the stack OVERLAPPED.
            if (WSAGetOverlappedResult(socket, &op, &size, TRUE, &flags)) return size;
            error = WSAGetLastError();
            check_stop(stop);
            if (wait == WAIT_TIMEOUT) throw StreamTimeout{};
        }
        throw Error{L"전송 연결이 끊겼습니다. (" + std::to_wstring(error) + L")", false, true};
    }
private:
    std::optional<SocketEvent> completed_;
};

class Stream {
public:
    Stream(SOCKET socket, std::stop_token stop, ConnectionPath path = ConnectionPath::lan)
        : socket_(socket), stop_(stop), path_(path) {}
    void protect(bool inbound, std::string_view expected, bool direct) {
        relayPeer_ = expected;
        if (!expected.empty()) path_ = direct ? ConnectionPath::externalDirect : ConnectionPath::relay;
        tlsDeadline_ = Clock::now() + 8s;
        try {
            tls_ = std::make_unique<remote::TlsStream>(
                [this](Bytes bytes) {
                    return read_socket(bytes, tlsDeadline_ ? time_left(*tlsDeadline_) : tlsTimeout_);
                }, [this](Data bytes) {
                    write_socket(bytes, tlsDeadline_);
                }, inbound);
        } catch (const std::exception& error) {
            throw Error{wide(error.what()), false, true};
        }
        tlsDeadline_.reset();
    }
    void use_stop(std::stop_token token) { stop_ = token; }
    void abort_receive() noexcept {
        if (control_) control_->cancel();
        else shutdown(socket_, SD_RECEIVE);
    }
    void use_socket_events() { socketEvents_.emplace(socket_, FD_READ | FD_WRITE | FD_CLOSE); }
    bool buffered() const noexcept { return tls_ && tls_->buffered(); }
    std::string_view relay_peer() const noexcept { return relayPeer_; }
    ConnectionPath path() const noexcept { return path_; }
    bool protected_stream() const noexcept { return tls_ != nullptr; }
    Data binding() const {
        if (!tls_) fail(L"TLS 연결을 확인할 수 없습니다.");
        return tls_->binding();
    }
    void apply_control(Control* control) {
        if (control && !socketEvents_) use_socket_events();
        control_ = control;
    }
    void keepalive() const {
        tcp_keepalive settings{1, 20000, 5000};
        DWORD returned = 0;
        WSAIoctl(socket_, SIO_KEEPALIVE_VALS, &settings, sizeof(settings),
                 nullptr, 0, &returned, nullptr, nullptr);
    }
    bool connected() const {
        char byte{};
        const int count = recv(socket_, &byte, 1, MSG_PEEK);
        return count > 0 || (count == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK);
    }
    Incoming watch_approval() const { return Incoming(socket_, FD_READ | FD_CLOSE); }
    void write(Data bytes, std::optional<Clock::time_point> deadline = std::nullopt) {
        if (!tls_) { write_socket(bytes, deadline); return; }
        tlsDeadline_ = deadline;
        using Batch = remote::TlsStream::Batch;
        const auto batch = control_ && control_->remote_active() ? Batch::background : Batch::normal;
        try { tls_->write(bytes, {}, batch); }
        catch (const std::exception& error) { throw Error{wide(error.what()), false, true}; }
    }
    // Coalesce fields from one message only. No timer and no delayed control traffic.
    void write_fields(std::initializer_list<Data> fields, std::optional<Clock::time_point> deadline = std::nullopt) {
        std::array<char, 1152> storage;
        size_t used{};
        for (auto field : fields) {
            if (field.empty()) continue;
            if (field.size() > storage.size() - used) {
                if (used) write({storage.data(), used}, deadline);
                used = 0;
                if (field.size() > storage.size()) { write(field, deadline); continue; }
            }
            std::memcpy(storage.data() + used, field.data(), field.size());
            used += field.size();
        }
        if (used) write({storage.data(), used}, deadline);
    }
    size_t read_some(Bytes bytes, Clock::duration timeout = stalled) {
        if (!tls_) return read_socket(bytes, timeout);
        const auto part = read_tls_view(bytes.size(), timeout);
        if (!part.empty()) std::memcpy(bytes.data(), part.data(), part.size());
        return part.size();
    }
    Data read_tls_view(size_t limit, Clock::duration timeout = stalled) {
        if (!tls_) fail(L"파일 수신에 필요한 TLS 연결이 없습니다.");
        if (control_) control_->wait();
        check_stop(stop_);
        tlsDeadline_.reset();
        tlsTimeout_ = timeout;
        try { return tls_->read_view(limit); }
        catch (const std::exception& error) { throw Error{wide(error.what()), false, true}; }
    }
private:
    void write_socket(Data bytes, std::optional<Clock::time_point> deadline) {
        // Apply remote start/stop on the file worker. Never touch a live socket from the UI.
        const bool active = control_ ? control_->remote_active() : interactive_;
        if (active != interactive_ && relayPeer_.empty()) {
            interactive_ = active;
            const int capacity = active ? 128 * 1024 : transferBuffer;
            setsockopt(socket_, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&capacity), sizeof(capacity));
        }
        while (!bytes.empty()) {
            if (control_) control_->wait();
            check_stop(stop_);
            if (deadline) (void)time_left(*deadline);
            const int sent = ::send(socket_, bytes.data(), static_cast<int>(bytes.size()), 0);
            if (sent > 0) {
                bytes = bytes.subspan(sent);
            } else {
                const auto error = WSAGetLastError();
                if (sent != SOCKET_ERROR || error != WSAEWOULDBLOCK)
                    throw Error{L"전송 연결이 끊겼습니다. (" + std::to_wstring(error) + L")", false, true};
                const auto timeout = deadline ? time_left(*deadline) : stalled;
                if (socketEvents_) wait(true, timeout);
                else {
                    const auto count = sending_.run(socket_, true, const_cast<char*>(bytes.data()), bytes.size(), timeout, stop_);
                    if (!count) throw Error{L"상대 PC가 연결을 닫았습니다.", false, true};
                    bytes = bytes.subspan(count);
                }
            }
        }
    }
    size_t read_socket(Bytes bytes, Clock::duration timeout) {
        for (;;) {
            if (control_) control_->wait();
            check_stop(stop_);
            const int count = recv(socket_, bytes.data(), static_cast<int>(bytes.size()), 0);
            if (count > 0) return static_cast<size_t>(count);
            if (count == 0) throw Error{L"상대 PC가 연결을 닫았습니다.", false, true};
            const auto error = WSAGetLastError();
            if (error != WSAEWOULDBLOCK)
                throw Error{L"전송 연결이 끊겼습니다. (" + std::to_wstring(error) + L")", false, true};
            if (socketEvents_) wait(false, timeout);
            else {
                const auto received = receiving_.run(socket_, false, bytes.data(), bytes.size(), timeout, stop_);
                if (!received) throw Error{L"상대 PC가 연결을 닫았습니다.", false, true};
                return received;
            }
        }
    }
public:
    void read(Bytes bytes, Clock::duration timeout = stalled) {
        while (!bytes.empty()) bytes = bytes.subspan(read_some(bytes, timeout));
    }
    void read_until(Bytes bytes, Clock::time_point deadline) {
        while (!bytes.empty()) bytes = bytes.subspan(read_some(bytes, time_left(deadline)));
    }
    void finish_writing() const noexcept { shutdown(socket_, SD_SEND); }
    void wait_for_peer_close() {
        // A receipt was already sent. Peer close and expiry are both terminal.
        char trailing{};
        try { receiving_.run(socket_, false, &trailing, 1, 1s, stop_); }
        catch (const Error&) {}
    }
    void put(char value, std::optional<Clock::time_point> deadline = std::nullopt) {
        write({&value, 1}, deadline);
    }
    char get(Clock::duration timeout = stalled) {
        char value{};
        read({&value, 1}, timeout);
        return value;
    }
    void write_number(std::uint64_t value) { write(encode_number(value)); }
    std::uint64_t read_number() {
        Number encoded{};
        read(encoded);
        return decode_number({encoded.data(), encoded.size()});
    }
private:
    void wait(bool writing, Clock::duration timeout) {
        const long events = FD_CLOSE | (writing ? FD_WRITE : FD_READ);
        if (!control_) {
            const auto deadline = Clock::now() + timeout;
            if (socketEvents_->wait_for_traffic(events, deadline, stop_) != 0) return;
            check_stop(stop_);
            throw StreamTimeout{};
        }
        auto deadline = Clock::now() + timeout;
        do {
            if (control_->wait()) deadline = Clock::now() + timeout;
            if (socketEvents_->wait_for_traffic(events, deadline, stop_, control_->pause_event()) == 1) return;
            check_stop(stop_);
        } while (Clock::now() < deadline || control_->paused());
        check_stop(stop_);
        throw StreamTimeout{};
    }
    SOCKET socket_;
    std::stop_token stop_;
    Control* control_{};
    bool interactive_{};
    SocketOperation receiving_, sending_;
    std::optional<Incoming> socketEvents_;
    std::unique_ptr<remote::TlsStream> tls_;
    std::string relayPeer_;
    std::optional<Clock::time_point> tlsDeadline_;
    Clock::duration tlsTimeout_ = stalled;
    ConnectionPath path_ = ConnectionPath::lan;
};

Session new_session() {
    Session session{};
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(session.data()),
                        static_cast<ULONG>(session.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
        fail(L"연결 식별자를 만들 수 없습니다.");
    return session;
}

constexpr std::wstring_view wifiDirectAdapter = L"Microsoft Wi-Fi Direct Virtual Adapter";
struct Subnet {
    ULONG address, mask;
    bool wifiDirect;
    ULONG interfaceIndex{}, ethernetIndex{}, metric{};
};
std::optional<std::vector<Subnet>> read_subnets(bool classifyEthernet = false) {
    constexpr ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                            GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_SKIP_FRIENDLY_NAME;
    ULONG size = 15000;
    std::vector<char> buffer(size);
    auto* adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
    auto status = GetAdaptersAddresses(AF_INET, flags, nullptr, adapters, &size);
    if (status == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(size);
        adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
        status = GetAdaptersAddresses(AF_INET, flags, nullptr, adapters, &size);
    }
    std::vector<Subnet> result;
    if (status != NO_ERROR) return std::nullopt;
    for (auto* adapter = adapters; adapter; adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp || adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        ULONG ethernetIndex{};
        if (classifyEthernet && adapter->IfType == IF_TYPE_ETHERNET_CSMACD) {
            MIB_IF_ROW2 link{};
            link.InterfaceLuid = adapter->Luid;
            if (GetIfEntry2(&link) == NO_ERROR && link.InterfaceAndOperStatusFlags.HardwareInterface &&
                link.MediaConnectState == MediaConnectStateConnected)
                ethernetIndex = adapter->IfIndex;
        }
        for (auto* item = adapter->FirstUnicastAddress; item; item = item->Next) {
            if (item->OnLinkPrefixLength == 0 || item->OnLinkPrefixLength > 32 ||
                item->Address.lpSockaddr->sa_family != AF_INET) continue;
            const auto* address = reinterpret_cast<const sockaddr_in*>(item->Address.lpSockaddr);
            const auto index = item->DadState == IpDadStatePreferred ? ethernetIndex : 0;
            result.push_back({address->sin_addr.s_addr, htonl(0xffffffffUL << (32 - item->OnLinkPrefixLength)),
                              adapter->Description && std::wstring_view(adapter->Description).starts_with(wifiDirectAdapter),
                              adapter->IfIndex, index, adapter->Ipv4Metric});
        }
    }
    return result;
}

std::vector<Subnet> subnets() { return read_subnets().value_or(std::vector<Subnet>{}); }

class ReceiveSubnets {
public:
    ReceiveSubnets() {
        if (NotifyUnicastIpAddressChange(AF_INET, changed<MIB_UNICASTIPADDRESS_ROW>, this, FALSE, &addresses_) != NO_ERROR)
            return;
        watching_ = NotifyIpInterfaceChange(AF_INET, changed<MIB_IPINTERFACE_ROW>, this, FALSE, &interfaces_) == NO_ERROR;
    }
    ~ReceiveSubnets() {
        if (interfaces_) CancelMibChangeNotify2(interfaces_);
        if (addresses_) CancelMibChangeNotify2(addresses_);
    }
    const std::vector<Subnet>& get() {
        if (!watching_ || dirty_.exchange(false)) {
            if (auto next = read_subnets()) networks_ = std::move(*next);
            else {
                networks_.clear();
                dirty_.store(true);
            }
        }
        return networks_;
    }

private:
    template<class Row>
    static void CALLBACK changed(void* context, Row*, MIB_NOTIFICATION_TYPE) {
        static_cast<ReceiveSubnets*>(context)->dirty_.store(true);
    }
    HANDLE addresses_{}, interfaces_{};
    bool watching_{};
    std::atomic_bool dirty_{true};
    std::vector<Subnet> networks_;
};

struct DirectInterface {
    std::wstring address;
    ULONG scope{};
};

std::optional<DirectInterface> wifi_direct_interface() {
    ULONG size = 15'000;
    std::vector<char> buffer(size);
    auto* adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
    constexpr ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    auto status = GetAdaptersAddresses(AF_INET6, flags, nullptr, adapters, &size);
    if (status == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(size);
        adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
        status = GetAdaptersAddresses(AF_INET6, flags, nullptr, adapters, &size);
    }
    if (status != NO_ERROR) return {};
    std::optional<DirectInterface> result;
    for (auto* adapter = adapters; adapter; adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp || !adapter->Description ||
            !std::wstring_view(adapter->Description).starts_with(wifiDirectAdapter)) continue;
        for (auto* item = adapter->FirstUnicastAddress; item; item = item->Next) {
            const auto* address = reinterpret_cast<const sockaddr_in6*>(item->Address.lpSockaddr);
            if (item->DadState != IpDadStatePreferred || !IN6_IS_ADDR_LINKLOCAL(&address->sin6_addr)) continue;
            if (result) return {};
            wchar_t text[INET6_ADDRSTRLEN]{};
            if (InetNtopW(AF_INET6, &address->sin6_addr, text, std::size(text)))
                result = DirectInterface{text, adapter->Ipv6IfIndex};
        }
    }
    return result;
}

bool is_loopback(ULONG address) { return (ntohl(address) >> 24) == 127; }
bool direct_subnet(const Subnet& network, ULONG local, ULONG remote) {
    return network.wifiDirect && network.address == local && ((local ^ remote) & network.mask) == 0;
}
ConnectionPath local_connection_path(SOCKET socket, ULONG remote, const std::vector<Subnet>& networks) {
    sockaddr_in local{};
    int length = sizeof(local);
    if (getsockname(socket, reinterpret_cast<sockaddr*>(&local), &length) == 0 && local.sin_family == AF_INET &&
        std::ranges::any_of(networks, [&](const Subnet& network) {
            return direct_subnet(network, local.sin_addr.s_addr, remote);
        })) return ConnectionPath::wifiDirect;
    return ConnectionPath::lan;
}
bool is_nearby(ULONG address, const std::vector<Subnet>& networks) {
    return is_loopback(address) || std::ranges::any_of(networks, [address](const Subnet& network) {
        return ((address ^ network.address) & network.mask) == 0;
    });
}
int udp_read(SOCKET socket, Bytes buffer, sockaddr_in& remote) {
    int length = sizeof(remote);
    return recvfrom(socket, buffer.data(), static_cast<int>(buffer.size()), 0,
                    reinterpret_cast<sockaddr*>(&remote), &length);
}
void udp_write(SOCKET socket, std::string_view message, const sockaddr_in& target) {
    sendto(socket, message.data(), static_cast<int>(message.size()), 0,
           reinterpret_cast<const sockaddr*>(&target), sizeof(target));
}
void allow_broadcast(SOCKET socket) {
    const BOOL enabled = TRUE;
    if (setsockopt(socket, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&enabled), sizeof(enabled)) != 0)
        system_error(L"기기 검색을 시작할 수 없습니다.", WSAGetLastError());
}
LPFN_WSARECVMSG enable_discovery_interfaces(SOCKET socket) {
    const DWORD enabled = 1;
    GUID extension = WSAID_WSARECVMSG;
    LPFN_WSARECVMSG receive{};
    DWORD bytes{};
    if (setsockopt(socket, IPPROTO_IP, IP_PKTINFO, reinterpret_cast<const char*>(&enabled), sizeof(enabled)) != 0 ||
        WSAIoctl(socket, SIO_GET_EXTENSION_FUNCTION_POINTER, &extension, sizeof(extension), &receive,
                 sizeof(receive), &bytes, nullptr, nullptr) != 0)
        system_error(L"기기 광고의 네트워크 인터페이스를 확인할 수 없습니다.", WSAGetLastError());
    return receive;
}

int receive_discovery(LPFN_WSARECVMSG receive, SOCKET socket, Bytes buffer, sockaddr_in& peer, IN_PKTINFO& path) {
    WSABUF bytes{static_cast<ULONG>(buffer.size()), buffer.data()};
    alignas(WSACMSGHDR) char control[WSA_CMSG_SPACE(sizeof(IN_PKTINFO))]{};
    WSAMSG message{reinterpret_cast<sockaddr*>(&peer), sizeof(peer), &bytes, 1,
                   {static_cast<ULONG>(sizeof(control)), control}, 0};
    DWORD received{};
    if (receive(socket, &message, &received, nullptr, nullptr) != 0) return -1;
    for (auto* header = WSA_CMSG_FIRSTHDR(&message); header; header = WSA_CMSG_NXTHDR(&message, header)) {
        if (header->cmsg_level == IPPROTO_IP && header->cmsg_type == IP_PKTINFO &&
            header->cmsg_len >= WSA_CMSG_LEN(sizeof(path))) {
            std::memcpy(&path, WSA_CMSG_DATA(header), sizeof(path));
            break;
        }
    }
    return static_cast<int>(received);
}

void send_discovery(SOCKET socket, std::string_view text, sockaddr_in target, const Subnet& source) {
    WSABUF bytes{static_cast<ULONG>(text.size()), const_cast<char*>(text.data())};
    alignas(WSACMSGHDR) char control[WSA_CMSG_SPACE(sizeof(IN_PKTINFO))]{};
    WSAMSG message{};
    message.name = reinterpret_cast<sockaddr*>(&target);
    message.namelen = sizeof(target);
    message.lpBuffers = &bytes;
    message.dwBufferCount = 1;
    message.Control = {static_cast<ULONG>(sizeof(control)), control};
    auto* header = WSA_CMSG_FIRSTHDR(&message);
    header->cmsg_level = IPPROTO_IP;
    header->cmsg_type = IP_PKTINFO;
    header->cmsg_len = WSA_CMSG_LEN(sizeof(IN_PKTINFO));
    IN_PKTINFO path{};
    path.ipi_addr.s_addr = source.address;
    path.ipi_ifindex = source.interfaceIndex;
    std::memcpy(WSA_CMSG_DATA(header), &path, sizeof(path));
    DWORD sent{};
    WSASendMsg(socket, &message, 0, &sent, nullptr, nullptr);
}

void broadcast(SOCKET socket, std::string_view message, const std::vector<Subnet>& networks) {
    std::set<std::pair<ULONG, ULONG>> sent;
    for (const auto& network : networks) {
        const auto address = network.address | ~network.mask;
        if (network.interfaceIndex && network.mask != INADDR_BROADCAST &&
            sent.emplace(network.interfaceIndex, address).second)
            send_discovery(socket, message, endpoint(address), network);
    }
}
bool other_pc(const sockaddr_in& remote, const std::vector<Subnet>& networks) {
    const auto address = remote.sin_addr.s_addr;
    return !is_loopback(address) && is_nearby(address, networks) &&
           std::ranges::none_of(networks, [address](const Subnet& subnet) { return subnet.address == address; });
}

std::optional<std::wstring> advertised_name(std::string_view encoded) {
    if (encoded.empty() || encoded.size() > maximumPcName * 4) return {};
    std::array<wchar_t, maximumPcName> buffer;
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, encoded.data(),
        static_cast<int>(encoded.size()), buffer.data(), static_cast<int>(buffer.size()));
    if (!count) return {};
    const std::wstring_view decoded(buffer.data(), static_cast<size_t>(count));
    if (!valid_pc_name(decoded)) return {};
    return std::wstring(decoded);
}

std::optional<Peer> presence_peer(std::string_view wire, const sockaddr_in& remote,
                                  std::span<const Subnet> networks = {}) {
    const bool leaving = wire.starts_with(deviceBye);
    if (!leaving && !wire.starts_with(versionHello) && !wire.starts_with(versionReply)) return {};
    if (wire.size() < versionHello.size() + Session{}.size() + deviceIdSize) return {};
    wire.remove_prefix(versionHello.size());
    const auto session = wire.substr(0, Session{}.size());
    wire.remove_prefix(Session{}.size());
    const auto deviceId = wire.substr(0, deviceIdSize);
    if (!remote::valid_device_id(deviceId)) return {};
    wire.remove_prefix(deviceIdSize);
    std::wstring appVersion;
    bool hasApps{};
    bool linuxDevice{};
    bool linuxLogin{};
    std::uint64_t revision{};
    if (!leaving) {
        const auto revisionEnd = wire.find('\t');
        if (revisionEnd == 0 || revisionEnd > 19) return {};
        const auto parsed = std::from_chars(wire.data(), wire.data() + revisionEnd, revision);
        if (parsed.ec != std::errc{} || parsed.ptr != wire.data() + revisionEnd || !revision ||
            revision > INT64_MAX) return {};
        wire.remove_prefix(revisionEnd + 1);
        const auto separator = wire.find('\t');
        if (separator > 24) return {};
        const auto version = wire.substr(0, separator);
        if (std::ranges::count(version, '.') != 2 || version.front() == '.' || version.back() == '.' ||
            version.find("..") != version.npos || version.find_first_not_of("0123456789.") != version.npos) return {};
        appVersion.assign(version.begin(), version.end());
        wire.remove_prefix(separator + 1);
        if (wire.size() < 2 || wire[1] != '\t' || wire[0] < '0' || wire[0] > presence::linuxLogin) return {};
        hasApps = wire.front() == '1';
        linuxLogin = wire.front() == presence::linuxLogin;
        linuxDevice = linuxLogin || wire.front() == presence::linuxDesktop;
        wire.remove_prefix(2);
    }
    constexpr std::string_view androidSuffix = "\xe2\x81\xa3";
    const bool mobile = !leaving && wire.ends_with(androidSuffix);
    if (mobile && linuxDevice) return {};
    if (mobile) wire.remove_suffix(androidSuffix.size());
    std::wstring name;
    if (leaving) {
        if (!wire.empty()) return {};
    } else {
        auto decoded = advertised_name(wire);
        if (!decoded) return {};
        name = std::move(*decoded);
    }
    const auto address = remote.sin_addr.s_addr;
    const auto direct = std::ranges::any_of(networks, [address](const Subnet& subnet) {
        return subnet.wifiDirect && ((address ^ subnet.address) & subnet.mask) == 0;
    });
    return Peer{std::move(name), address_text(remote), std::string(session), !leaving, std::string(deviceId), mobile,
                std::move(appVersion), direct, hasApps, revision, leaving, linuxDevice, linuxLogin};
}

} // namespace

bool valid_pc_name(std::wstring_view name) {
    return name.size() <= maximumPcName && name.find_first_not_of(L' ') != std::wstring_view::npos &&
           std::ranges::none_of(name, [](wchar_t ch) {
               return ch < 32 || (ch >= 0x7f && ch <= 0x9f) || (ch >= 0x202a && ch <= 0x202e) ||
                      (ch >= 0x2066 && ch <= 0x2069);
           });
}

struct AdvertisedName::State {
    explicit State(std::wstring initial) : value(std::move(initial)) {}
    std::mutex mutex;
    std::wstring value;
    std::wstring wifiDirectName, wifiDirectSsid;
    bool hasApps{};
    std::uint64_t wifiDirectRevision{};
    SocketEvent changed;
};
void AdvertisedName::set_wifi_direct(std::wstring deviceName, std::wstring ssid) {
    std::lock_guard lock(state_->mutex);
    if (state_->wifiDirectName == deviceName && state_->wifiDirectSsid == ssid) return;
    state_->wifiDirectName = std::move(deviceName);
    state_->wifiDirectSsid = std::move(ssid);
    ++state_->wifiDirectRevision;
    WSASetEvent(state_->changed.value);
}
AdvertisedName::AdvertisedName(std::wstring name) : state_(std::make_unique<State>(std::move(name))) {}
AdvertisedName::~AdvertisedName() = default;
void AdvertisedName::announce() { WSASetEvent(state_->changed.value); }
void AdvertisedName::set_has_apps(bool available) {
    std::lock_guard lock(state_->mutex);
    if (state_->hasApps == available) return;
    state_->hasApps = available;
    WSASetEvent(state_->changed.value);
}
void AdvertisedName::set(std::wstring name) {
    std::lock_guard lock(state_->mutex);
    if (state_->value == name) return;
    state_->value = std::move(name);
    WSASetEvent(state_->changed.value);
}

struct AddressChange {
    WSAEVENT event;
    HANDLE handle{};
    std::atomic_bool pending{};
    explicit AddressChange(WSAEVENT changedEvent) : event(changedEvent) {
        NotifyUnicastIpAddressChange(AF_UNSPEC, changed, this, FALSE, &handle);
    }
    ~AddressChange() { if (handle) CancelMibChangeNotify2(handle); }
    static void CALLBACK changed(void* context, MIB_UNICASTIPADDRESS_ROW*, MIB_NOTIFICATION_TYPE) {
        auto& self = *static_cast<AddressChange*>(context);
        self.pending = true;
        WSASetEvent(self.event);
    }
};

struct Presence {
    static void listen(std::stop_token stop, AdvertisedName& identity, std::string_view deviceId,
                       const Receiver& callbacks,
                       const std::function<std::string(std::string_view)>& signOffer,
                       const std::function<void(std::string_view)>& readOffer) {
        const auto wake = identity.state_->changed.value;
        SocketEvent cancelled;
        std::stop_callback cancel(stop, [&] { WSASetEvent(cancelled.value); });
        AddressChange addressChange(wake);
        const WSAEVENT events[]{cancelled.value, wake};
        while (!stop.stop_requested()) {
            WSAResetEvent(wake);
            try {
                Socket socket(SOCK_DGRAM);
                bind_port(socket);
                allow_broadcast(socket);
                run(socket, stop, identity, callbacks.peerChanged, deviceId, callbacks.ready, signOffer,
                    readOffer, addressChange, callbacks.updatePublished);
                return;
            } catch (const Error& problem) {
                if (stop.stop_requested()) return;
                if (callbacks.discoveryFailed) callbacks.discoveryFailed(problem.message);
                else if (callbacks.failed) callbacks.failed(problem.message);
            }
            if (WSAWaitForMultipleEvents(2, events, FALSE, WSA_INFINITE, FALSE) != WSA_WAIT_EVENT_0 + 1)
                return;
        }
    }

    static void run(SOCKET socket, std::stop_token stop, AdvertisedName& identity,
                    const std::function<void(const Peer&)>& changed, std::string_view deviceId,
                    const std::function<void()>& started,
                    const std::function<std::string(std::string_view)>& signOffer,
                    const std::function<void(std::string_view)>& readOffer,
                    AddressChange& addressChange, const std::function<void()>& updatePublished) {
        std::string lastCatalog;
        Incoming incoming(socket, FD_READ);
        const auto receive = enable_discovery_interfaces(socket);
        const auto id = new_session();
        const std::string session(id.begin(), id.end());
        auto& name = *identity.state_;
        std::string directOffer;
        std::uint64_t offerRevision{}, settingsRevision{};
        std::wstring linkLocal;
        const auto snapshot = [&] {
            std::lock_guard lock(name.mutex);
            WSAResetEvent(name.changed.value);
            if (signOffer && name.wifiDirectRevision) {
                const auto adapter = name.wifiDirectName.empty() ? std::nullopt : wifi_direct_interface();
                const auto nextAddress = adapter ? adapter->address : std::wstring{};
                if (name.wifiDirectRevision != settingsRevision || nextAddress != linkLocal) {
                    settingsRevision = name.wifiDirectRevision;
                    linkLocal = nextAddress;
                    directOffer = signOffer(session + std::to_string(++offerRevision) + '\t' +
                        utf8(name.wifiDirectName) + '\t' + utf8(linkLocal));
                }
            }
            return std::string(name.hasApps ? "1\t" : "0\t") + utf8(name.value.empty() ? computer_name() : name.value);
        };
        std::string display = snapshot();
        std::uint64_t revision = 1;
        const auto versioned = [&](std::string_view prefix) {
            return std::string(prefix) + session + std::string(deviceId) + std::to_string(revision) + '\t' +
                FW3_TRANSFER_APP_VERSION + '\t' + display;
        };
        auto networks = subnets();
        const auto announce = [&] {
            broadcast(socket, versioned(versionHello), networks);
            if (!directOffer.empty()) broadcast(socket, directOffer, networks);
        };
        announce();
        if (changed) broadcast(socket, deviceProbe, networks);
        if (started) started();
        while (const auto event = incoming.next_event(stop, name.changed.value)) {
            if (event == 2) {
                auto updated = snapshot();
                if (updated != display) {
                    display = std::move(updated);
                    ++revision;
                }
                const bool reconnected = addressChange.pending.exchange(false);
                if (reconnected) {
                    networks = subnets();
                    if (updatePublished) updatePublished();
                }
                announce();
                if (reconnected && changed) broadcast(socket, deviceProbe, networks);
                continue;
            }
            std::array<char, 512> buffer{};
            sockaddr_in remote{};
            IN_PKTINFO path{};
            const int count = receive_discovery(receive, socket, buffer, remote, path);
            if (count <= 0) continue;
            const std::string_view message(buffer.data(), count);
            if (!is_nearby(remote.sin_addr.s_addr, networks)) continue;
            if (updatePublished && remote.sin_addr.s_addr==htonl(0xc0a80199u) &&
                fw3::updates::accept_notice(message,lastCatalog)) {
                updatePublished();
                continue;
            }
            const auto reply = [&](std::string_view packet) {
                const auto link = std::ranges::find_if(networks, [&](const Subnet& network) {
                    return network.interfaceIndex == path.ipi_ifindex &&
                           !((network.address ^ remote.sin_addr.s_addr) & network.mask) &&
                           (path.ipi_addr.s_addr == network.address ||
                            path.ipi_addr.s_addr == (network.address | ~network.mask) ||
                            path.ipi_addr.s_addr == INADDR_BROADCAST);
                });
                if (link != networks.end()) send_discovery(socket, packet, remote, *link);
                else if (is_loopback(remote.sin_addr.s_addr)) udp_write(socket, packet, remote);
            };
            if (message == deviceProbe) {
                reply(versioned(versionReply));
                if (!directOffer.empty()) reply(directOffer);
                continue;
            }
            if (is_wifi_direct_offer(message)) {
                if (readOffer && other_pc(remote, networks) && ntohs(remote.sin_port) == port) readOffer(message);
                continue;
            }
            if (!other_pc(remote, networks) || ntohs(remote.sin_port) != port) continue;
            const auto peer = presence_peer(message, remote, networks);
            if (!peer || peer->deviceId == deviceId) continue;
            if (message.starts_with(versionHello)) {
                reply(versioned(versionReply));
                if (!directOffer.empty()) reply(directOffer);
            }
            if (changed) changed(*peer);
        }
        broadcast(socket, std::string(deviceBye) + session + std::string(deviceId), subnets());
    }
};

// One writer per Control. Allocate wait handles only for a rate-limited payload.
struct FilePacer {
    explicit FilePacer(std::stop_token token) : cancelled(token) {}
    StopEvent cancelled;
    std::unique_ptr<void, decltype(&CloseHandle)> timer{
        CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                               TIMER_MODIFY_STATE | SYNCHRONIZE), CloseHandle};
    Clock::time_point due{Clock::now()};
};

struct Control::State {
    std::unique_ptr<FilePacer> pacer;
    std::atomic_bool remoteActive{};
    std::stop_source stop;
    std::mutex mutex;
    std::condition_variable_any changed;
    std::deque<Action> pending;
    std::atomic_bool paused{};
    bool linked{};
    bool stopRequested{};
    SocketEvent wake;
    std::optional<SocketEvent> pauseWake;

    void set_paused(bool value) {
        paused = value;
        if (value) WSASetEvent(pauseWake->value);
        else WSAResetEvent(pauseWake->value);
    }
};
Control::Control() : state_(std::make_unique<State>()) {}
Control::~Control() = default;
std::stop_token Control::token() const { return state_->stop.get_token(); }
bool Control::paused() const { return state_->paused; }
void* Control::pause_event() const { return state_->pauseWake ? state_->pauseWake->value : WSA_INVALID_EVENT; }
bool Control::supports_remote() const {
    std::lock_guard lock(state_->mutex);
    return state_->linked;
}
bool Control::wait() const {
    if (!paused()) return false;
    std::unique_lock lock(state_->mutex);
    state_->changed.wait(lock, token(), [&] { return !paused(); });
    return true;
}
void Control::set_remote_active(bool active) noexcept { state_->remoteActive.store(active, std::memory_order_relaxed); }
bool Control::remote_active() const noexcept { return state_->remoteActive.load(std::memory_order_relaxed); }

void Control::pace(std::uint64_t bytes, std::uint64_t rate) const {
    using namespace std::chrono;
    if (!rate || !bytes) return;
    const auto stop = token();
    if (!state_->pacer) state_->pacer = std::make_unique<FilePacer>(stop);
    auto& pacer = *state_->pacer;
    const auto interval = ceil<Clock::duration>(duration<double>(double(bytes) / double(rate)));
    const auto now = Clock::now();
    // Charge the previous write to this interval, but never save up a burst after a stall.
    pacer.due = std::max(pacer.due + interval, now);
    const auto remaining = pacer.due - now;
    if (remaining > Clock::duration::zero()) {
        using Units = duration<LONGLONG, std::ratio<1, 10000000>>;
        LARGE_INTEGER when{};
        when.QuadPart = -ceil<Units>(remaining).count();
        if (pacer.timer && pacer.cancelled &&
            SetWaitableTimerEx(pacer.timer.get(), &when, 0, nullptr, nullptr, nullptr, 0)) {
            const HANDLE handles[]{pacer.cancelled.get(), pacer.timer.get()};
            if (WaitForMultipleObjects(2, handles, FALSE, INFINITE) == WAIT_FAILED)
                system_error(L"파일 전송 속도 제어에 실패했습니다.", GetLastError());
        } else {
            std::unique_lock lock(state_->mutex);
            state_->changed.wait_until(lock, stop, pacer.due, [] { return false; });
        }
    }
    if (wait()) pacer.due = Clock::now();
    check_stop(stop);
}

void Control::request(Action action) {
    {
        std::lock_guard lock(state_->mutex);
        if (state_->linked) {
            if (action == Action::stop) state_->stopRequested = true;
            if (state_->pending.empty() || state_->pending.back() != action) state_->pending.push_back(action);
            WSASetEvent(state_->wake.value);
            return;
        }
    }
    if (action == Action::stop) cancel();
}
void Control::cancel() { state_->stop.request_stop(); }

struct ControlLink {
    ControlLink(std::unique_ptr<Socket> channel, std::shared_ptr<Control> shared, bool authority,
                const ControlUpdate& changed, std::unique_ptr<Stream> encrypted)
        : socket(std::move(channel)), secured(std::move(encrypted)), control(std::move(shared)) {
        auto runWorker = [this, authority, changed](std::stop_token stop) {
            auto& shared = *this->control;
            auto& state = *shared.state_;
            try {
                run(stop, authority, changed);
            } catch (const Error&) {}
            bool stopRequested;
            {
                std::lock_guard lock(state.mutex);
                state.linked = false;
                stopRequested = std::exchange(state.stopRequested, false);
                state.pending.clear();
                WSAResetEvent(state.wake.value);
            }
            if (state.stop.stop_requested()) return;
            if (stopRequested) {
                shared.cancel();
                if (!stop.stop_requested() && changed) changed(TransferState::stopped, false);
            } else if (!stop.stop_requested() && !payloadFinished.load()) {
                if (state.paused) shared.cancel();
                if (changed) changed(TransferState::disconnected, true);
            }
        };
        auto& initial = *this->control->state_;
        std::lock_guard initialLock(initial.mutex);
        if (!initial.pauseWake) initial.pauseWake.emplace();
        initial.set_paused(false);
        worker = std::jthread(std::move(runWorker));
        initial.linked = true;
    }

    void finish_payload(Stream& data) {
        payloadFinished.store(true);
        data.apply_control(nullptr);
    }

    static char wire(Action action) {
        switch (action) {
        case Action::pause: return 'P';
        case Action::resume: return 'R';
        case Action::stop: return 'S';
        }
        return 'S';
    }
    void apply(char command, bool remote, const ControlUpdate& changed) {
        auto& state = *control->state_;
        if (command != 'P' && command != 'R') fail(L"잘못된 전송 제어 요청입니다.");
        {
            std::lock_guard lock(state.mutex);
            state.set_paused(command == 'P');
        }
        state.changed.notify_all();
        if (changed) changed(command == 'P' ? TransferState::paused : TransferState::running, remote);
    }

    void finish_stop(Stream& stream, bool authority, bool remote, const ControlUpdate& changed) {
        auto& state = *control->state_;
        {
            std::lock_guard lock(state.mutex);
            state.set_paused(true);
        }
        if (changed) changed(TransferState::stopped, remote);
        try {
            if (authority) {
                // Wait until the peer has read Stop before closing the data connection.
                const auto deadline = Clock::now() + 600ms;
                while (Clock::now() < deadline) {
                    if (stream.get(deadline - Clock::now()) == 'A') {
                        stream.put('F');
                        break;
                    }
                }
            } else {
                stream.put('A');
                stream.get(1s);
            }
            stream.finish_writing();
        } catch (const Error&) {
            // A missing acknowledgement must not prevent local cancellation.
        }
        control->cancel();
    }

    void run(std::stop_token stop, bool authority, const ControlUpdate& changed) {
        auto& state = *control->state_;
        Incoming incoming(*socket, FD_READ | FD_CLOSE);
        auto& stream = *secured;
        stream.use_stop(stop);
        stream.keepalive();
        std::optional<Clock::time_point> stopDeadline;
        while (!stop.stop_requested()) {
            const auto timeout = stopDeadline ? static_cast<DWORD>(
                std::chrono::ceil<std::chrono::milliseconds>(time_left(*stopDeadline)).count()) : WSA_INFINITE;
            const auto event = stream.buffered() ? 1 : incoming.next_event(stop, state.wake.value, timeout);
            if (!event) return;
            if (event == 2) {
                std::deque<Action> actions;
                {
                    std::lock_guard lock(state.mutex);
                    actions.swap(state.pending);
                    WSAResetEvent(state.wake.value);
                }
                for (const auto action : actions) {
                    const char command = wire(action);
                    if (command == 'S' && !stopDeadline) stopDeadline = Clock::now() + 2s;
                    stream.put(authority ? static_cast<char>(command + ('a' - 'A')) : command, stopDeadline);
                    if (!authority) continue;
                    if (command == 'S') {
                        finish_stop(stream, true, false, changed);
                        return;
                    }
                    apply(command, false, changed);
                }
            } else {
                char command{};
                stream.read({&command, 1}, stopDeadline ? time_left(*stopDeadline) : 4s);
                const bool remote = authority || (command >= 'a' && command <= 'z');
                if (!authority && remote) command -= 'a' - 'A';
                if (command != 'P' && command != 'R' && command != 'S') fail(L"잘못된 전송 제어 요청입니다.");
                if (authority) stream.put(command);
                if (command == 'S') {
                    finish_stop(stream, authority, remote, changed);
                    return;
                }
                apply(command, remote, changed);
            }
        }
    }

    std::unique_ptr<Socket> socket;
    std::unique_ptr<Stream> secured;
    std::shared_ptr<Control> control;
    std::atomic_bool payloadFinished{};
    std::jthread worker;
};

namespace {
using PublicKey = std::array<char, sizeof(BCRYPT_ECCKEY_BLOB) + 64>;
using PrivateKey = std::array<char, sizeof(BCRYPT_ECCKEY_BLOB) + 96>;
using Proof = std::array<char, 64>;

std::string hex_id(Data bytes) {
    constexpr std::string_view alphabet = "0123456789abcdef";
    std::string result;
    result.reserve(bytes.size() * 2);
    for (const unsigned char byte : bytes) {
        result.push_back(alphabet[byte >> 4]);
        result.push_back(alphabet[byte & 15]);
    }
    return result;
}

Digest digest_of(std::initializer_list<Data> fields) {
    Sha256 hash;
    for (const auto field : fields) hash.add(field);
    return hash.digest();
}

DWORD rename_without_replacement(HANDLE file, const fs::path& destination) {
    const auto path = extended_path(destination).native();
    const auto bytes = path.size() * sizeof(wchar_t);
    const auto size = offsetof(FILE_RENAME_INFO, FileName) + bytes + sizeof(wchar_t);
    auto storage = std::make_unique<char[]>(size);
    auto* rename = reinterpret_cast<FILE_RENAME_INFO*>(storage.get());
    rename->ReplaceIfExists = FALSE;
    rename->RootDirectory = nullptr;
    rename->FileNameLength = static_cast<DWORD>(bytes);
    std::memcpy(rename->FileName, path.data(), bytes);
    return SetFileInformationByHandle(file, FileRenameInfo, rename, static_cast<DWORD>(size)) ?
        ERROR_SUCCESS : GetLastError();
}

class DeviceKey {
public:
    explicit DeviceKey(const fs::path& folder) {
        try {
            const auto keyPath = folder / L"device-key.bin";
            if (!load(keyPath)) {
                if (BCryptGenerateKeyPair(BCRYPT_ECDSA_P256_ALG_HANDLE, &key_, 256, 0) < 0 ||
                    BCryptFinalizeKeyPair(key_, 0) < 0)
                    fail(L"PC 인증 키를 생성할 수 없습니다.");
                save(keyPath);
            }
            ULONG written{};
            if (BCryptExportKey(key_, nullptr, BCRYPT_ECCPUBLIC_BLOB, bytes(public_), sizeof(public_), &written, 0) < 0 ||
                written != public_.size()) fail(L"PC 공개 키를 읽을 수 없습니다.");
        } catch (...) {
            release();
            throw;
        }
    }
    ~DeviceKey() { release(); }
    DeviceKey(const DeviceKey&) = delete;
    DeviceKey& operator=(const DeviceKey&) = delete;
    const PublicKey& public_key() const { return public_; }
    Proof sign(Digest digest) const {
        Proof result{};
        ULONG written{};
        if (BCryptSignHash(key_, nullptr, bytes(digest), sizeof(digest), bytes(result), sizeof(result),
                           &written, 0) < 0 || written != result.size()) fail(L"전송 인증에 실패했습니다.");
        return result;
    }
    static bool verify(PublicKey key, Digest digest, Proof proof) {
        BCRYPT_KEY_HANDLE imported{};
        if (BCryptImportKeyPair(BCRYPT_ECDSA_P256_ALG_HANDLE, nullptr, BCRYPT_ECCPUBLIC_BLOB,
                                &imported, bytes(key), sizeof(key), 0) < 0)
            return false;
        const bool valid = BCryptVerifySignature(imported, nullptr, bytes(digest), sizeof(digest),
                                                 bytes(proof), sizeof(proof), 0) >= 0;
        BCryptDestroyKey(imported);
        return valid;
    }
private:
    template<class Buffer> static PUCHAR bytes(Buffer& buffer) { return reinterpret_cast<PUCHAR>(buffer.data()); }
    void release() noexcept {
        if (key_) BCryptDestroyKey(key_);
        key_ = nullptr;
    }
    bool load(const fs::path& path) {
        const auto absolute = extended_path(fs::absolute(path));
        const File input(CreateFileW(absolute.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                     nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (input.value == INVALID_HANDLE_VALUE) {
            const auto error = GetLastError();
            if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return false;
            fail(L"저장된 PC 인증 키를 열 수 없습니다.");
        }
        BY_HANDLE_FILE_INFORMATION info{};
        if (GetFileType(input) != FILE_TYPE_DISK || !GetFileInformationByHandle(input, &info) ||
            info.nNumberOfLinks != 1 || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
            fail(L"저장된 PC 인증 키는 일반 파일이어야 합니다.");
        std::array<unsigned char, 4096> buffer{};
        DWORD count{};
        if (!ReadFile(input, buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr) ||
            !count || count == buffer.size()) fail(L"저장된 PC 인증 키가 올바르지 않습니다.");
        DATA_BLOB encrypted{count, buffer.data()}, clear{};
        if (!CryptUnprotectData(&encrypted, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &clear))
            fail(L"저장된 PC 인증 키를 복호화할 수 없습니다.");
        const bool loaded = clear.cbData == sizeof(PrivateKey) &&
            BCryptImportKeyPair(BCRYPT_ECDSA_P256_ALG_HANDLE, nullptr, BCRYPT_ECCPRIVATE_BLOB,
                                &key_, clear.pbData, clear.cbData, 0) >= 0;
        SecureZeroMemory(clear.pbData, clear.cbData);
        LocalFree(clear.pbData);
        if (!loaded) fail(L"저장된 PC 인증 키가 올바르지 않습니다.");
        return true;
    }
    void save(const fs::path& path) {
        PrivateKey buffer{};
        ULONG written{};
        if (BCryptExportKey(key_, nullptr, BCRYPT_ECCPRIVATE_BLOB, bytes(buffer), sizeof(buffer), &written, 0) < 0 ||
            written != buffer.size()) {
            SecureZeroMemory(buffer.data(), buffer.size());
            fail(L"PC 인증 키를 내보낼 수 없습니다.");
        }
        DATA_BLOB clear{written, bytes(buffer)}, encrypted{};
        const bool protectedKey = CryptProtectData(&clear, L"FW3 Transfer", nullptr, nullptr, nullptr,
                                                   CRYPTPROTECT_UI_FORBIDDEN, &encrypted) != FALSE;
        SecureZeroMemory(buffer.data(), buffer.size());
        if (!protectedKey) fail(L"PC 인증 키를 암호화할 수 없습니다.");
        const std::unique_ptr<void, decltype(&LocalFree)> owned(encrypted.pbData, LocalFree);
        const auto destination = fs::absolute(path);
        fs::create_directories(destination.parent_path());
        const auto temporary = extended_path(destination.parent_path() / (wide(hex_id(new_session())) + L".tmp"));
        File output(CreateFileW(temporary.c_str(), GENERIC_WRITE | DELETE, FILE_SHARE_READ | FILE_SHARE_DELETE,
                               nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (output.value == INVALID_HANDLE_VALUE) fail(L"PC 인증 키 임시 파일을 만들 수 없습니다.");
        struct DeleteUnpublished {
            HANDLE file;
            ~DeleteUnpublished() {
                if (!file) return;
                FILE_DISPOSITION_INFO disposition{TRUE};
                SetFileInformationByHandle(file, FileDispositionInfo, &disposition, sizeof(disposition));
            }
        } cleanup{output};
        DWORD saved{};
        if (!WriteFile(output, encrypted.pbData, encrypted.cbData, &saved, nullptr) ||
            saved != encrypted.cbData || !FlushFileBuffers(output)) fail(L"PC 인증 키를 저장할 수 없습니다.");
        if (rename_without_replacement(output, destination) == ERROR_SUCCESS) {
            cleanup.file = nullptr;
            return;
        }
        release();
        if (!load(path)) fail(L"PC 인증 키를 저장할 수 없습니다.");
    }
    BCRYPT_KEY_HANDLE key_{};
    PublicKey public_{};
};

std::string fingerprint(const PublicKey& key) { return hex_id(digest_of({key})); }

std::string signed_wifi_direct_offer(const DeviceKey& device, std::string_view body) {
    const auto key = device.public_key();
    const auto proof = device.sign(digest_of({wifiDirectOffer, body}));
    return std::string(wifiDirectOffer).append(key.data(), key.size()).append(proof.data(), proof.size()).append(body);
}

std::optional<WifiDirectOffer> verified_wifi_direct_offer(std::string_view wire, std::string_view ownId) {
    const bool groupMember = wire.starts_with(wifiDirectMember);
    const auto magic = groupMember ? wifiDirectMember : wifiDirectOffer;
    const auto header = magic.size() + PublicKey{}.size() + Proof{}.size();
    if (wire.size() < header + Session{}.size() + 3) return {};
    PublicKey key{};
    Proof proof{};
    std::copy_n(wire.begin() + magic.size(), key.size(), key.begin());
    std::copy_n(wire.begin() + magic.size() + key.size(), proof.size(), proof.begin());
    const auto body = wire.substr(header);
    if (!DeviceKey::verify(key, digest_of({magic, body}), proof)) return {};
    auto names = body.substr(Session{}.size());
    const auto first = names.find('\t');
    if (first == names.npos) return {};
    std::uint64_t revision{};
    const auto parsed = std::from_chars(names.data(), names.data() + first, revision);
    if (parsed.ec != std::errc{} || parsed.ptr != names.data() + first) return {};
    names.remove_prefix(first + 1);
    const auto separator = names.find('\t');
    if (separator == names.npos) return {};
    const auto label = names.substr(0, separator);
    if (groupMember && (ownId.empty() || label != ownId)) return {};
    std::wstring name;
    if (!groupMember && !label.empty()) {
        auto decoded = advertised_name(label);
        if (!decoded) return {};
        name = std::move(*decoded);
    }
    const auto literal = names.substr(separator + 1);
    if (!literal.empty() && (literal.size() >= INET6_ADDRSTRLEN ||
        literal.find_first_not_of("0123456789abcdefABCDEF:") != literal.npos)) return {};
    auto endpoint = wide(literal);
    IN6_ADDR address{};
    if (!endpoint.empty() && ((!groupMember && name.empty()) ||
        InetPtonW(AF_INET6, endpoint.c_str(), &address) != 1 || !IN6_IS_ADDR_LINKLOCAL(&address)))
        return {};
    auto deviceId = fingerprint(key);
    if (deviceId == ownId) return {};
    return WifiDirectOffer{std::move(deviceId), std::string(body.substr(0, Session{}.size())),
                           std::move(name), std::move(endpoint), revision, groupMember};
}

struct Authentication {
    PublicKey client{}, server{};
    Session clientNonce{}, serverNonce{};
    Data binding;

    Digest signed_data(std::string_view role, std::string_view payload = {}) const {
        return digest_of({role, client, server, clientNonce, serverNonce, payload, binding});
    }
};

Authentication request_auth(Stream& stream, const DeviceKey& key, std::string_view expected, std::string_view payload) {
    Authentication auth;
    auth.binding = stream.binding();
    auth.client = key.public_key();
    auth.clientNonce = new_session();
    stream.write_fields({auth.client, auth.clientNonce});
    stream.read(auth.server);
    stream.read(auth.serverNonce);
    Proof proof{};
    stream.read(proof);
    if ((!expected.empty() && fingerprint(auth.server) != expected) ||
        !DeviceKey::verify(auth.server, auth.signed_data("FW3 server"), proof))
        fail(L"받는 PC의 인증 키가 일치하지 않습니다.");
    stream.write_fields({encode_number(payload.size()), payload, key.sign(auth.signed_data("FW3 request", payload))});
    return auth;
}

struct AuthRequest {
    Authentication auth;
    std::string payload;
};

AuthRequest read_auth(Stream& stream, const DeviceKey& key, size_t limit) {
    AuthRequest request;
    auto& auth = request.auth;
    auth.binding = stream.binding();
    const auto helloDeadline = Clock::now() + 8s;
    stream.read_until(auth.client, helloDeadline);
    if (!stream.relay_peer().empty() && fingerprint(auth.client) != stream.relay_peer())
        fail(L"보내는 기기의 인증 키가 중계 연결과 일치하지 않습니다.");
    stream.read_until(auth.clientNonce, helloDeadline);
    auth.server = key.public_key();
    auth.serverNonce = new_session();
    stream.write_fields({auth.server, auth.serverNonce, key.sign(auth.signed_data("FW3 server"))}, helloDeadline);
    Number sizeBytes{};
    stream.read_until(sizeBytes, helloDeadline);
    const auto size = decode_number({sizeBytes.data(), sizeBytes.size()});
    if (size > limit) fail(L"전송 요청 정보가 너무 큽니다.");
    const auto requestDeadline = Clock::now() + 15s + std::chrono::seconds(size / blockSize);
    // Grow the buffer only as the peer delivers the authenticated request.
    std::array<char, 32 * 1024> chunk;
    for (auto remaining = static_cast<size_t>(size); remaining;) {
        const auto length = std::min(remaining, chunk.size());
        stream.read_until({chunk.data(), length}, requestDeadline);
        request.payload.append(chunk.data(), length);
        remaining -= length;
    }
    Proof proof{};
    stream.read_until(proof, requestDeadline);
    if (!DeviceKey::verify(auth.client, auth.signed_data("FW3 request", request.payload), proof))
        fail(L"보내는 PC를 인증할 수 없습니다.");
    return request;
}

void reply_auth(Stream& stream, const DeviceKey& key, const Authentication& auth, std::string_view decision) {
    stream.write_fields({decision, key.sign(auth.signed_data("FW3 response", decision))});
}

void finish_response(Stream& stream) {
    stream.finish_writing();
    stream.wait_for_peer_close();
}

void finish_authenticated_response(Stream& stream) {
    if (stream.get(4s) != 'A') fail(L"상대 PC가 수신 응답을 확인하지 않았습니다.");
    finish_response(stream);
}

std::string read_reply(Stream& stream, const Authentication& auth, size_t length) {
    std::string replyData(length, '\0');
    stream.read(replyData, approvalTime + 5s);
    Proof proof{};
    stream.read(proof);
    if (!DeviceKey::verify(auth.server, auth.signed_data("FW3 response", replyData), proof))
        fail(L"받는 PC의 응답을 인증할 수 없습니다.");
    return replyData;
}

struct RelayFileRoute {
    const tunnel::Settings& settings;
    const DeviceKey& key;
    std::string_view local, peer;
};

std::optional<tunnel::Settings> relay_settings_for_host(const fs::path& identityFolder) {
    try { return tunnel::read_settings(identityFolder); }
    catch (const Error&) {
        // Invalid or unreadable relay settings must not disable LAN hosting.
        return {};
    }
}

struct FileChannel {
    std::unique_ptr<Socket> socket;
    std::unique_ptr<Stream> stream;
};

FileChannel open_relay_file(const RelayFileRoute& route, std::stop_token stop, bool waiting = false) {
    const auto deadline = Clock::now() + 5s;
    std::mutex mutex;
    std::condition_variable_any retry;
    for (;;) {
        auto connection = tunnel::open(route.settings, route.local, waiting ? relay::Role::wait : relay::Role::dial,
                                       relay::Service::files, route.peer, stop, 6s);
        if (connection.status == relay::Reply::paired) {
            auto socket = std::make_unique<Socket>(connection.socket);
            connection.release();
            auto stream = std::make_unique<Stream>(*socket, stop);
            stream->protect(waiting, route.peer, connection.direct);
            return {std::move(socket), std::move(stream)};
        }
        if (waiting || connection.status != relay::Reply::unavailable || Clock::now() >= deadline)
            throw Error{L"상대 기기가 중계 서버에서 파일을 받을 준비가 되지 않았습니다.", true};
        // The other device opens its next relay socket after acknowledging the current phase.
        // Wait for that registration before restarting the file or control protocol.
        std::unique_lock lock(mutex);
        retry.wait_until(lock, stop, std::min(deadline, Clock::now() + 200ms), [] { return false; });
        check_stop(stop);
    }
}

FileChannel protected_local(std::unique_ptr<Socket> socket, std::stop_token stop) {
    auto stream = std::make_unique<Stream>(*socket, stop);
    stream->protect(false, {}, false);
    return {std::move(socket), std::move(stream)};
}

void verify_control(Stream& stream, const DeviceKey& device, std::string_view peer, const Session& session) {
    const auto request = read_auth(stream, device, session.size());
    if (fingerprint(request.auth.client) != peer || request.payload != std::string_view(session.data(), session.size()))
        fail(L"전송 제어 채널의 기기 또는 세션이 일치하지 않습니다.");
    reply_auth(stream, device, request.auth, "Y");
}

using FileIdentity = std::array<DWORD, 9>;

FileIdentity file_identity(const BY_HANDLE_FILE_INFORMATION& info) {
    return {info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow,
            info.nFileSizeHigh, info.nFileSizeLow, info.ftLastWriteTime.dwHighDateTime,
            info.ftLastWriteTime.dwLowDateTime, info.ftCreationTime.dwHighDateTime,
            info.ftCreationTime.dwLowDateTime};
}

Digest transfer_id(HANDLE file, const fs::path& path, const BY_HANDLE_FILE_INFORMATION& info) {
    // File ID plus name distinguishes hard links, and timestamps distinguish ordinary edits.
    Sha256 hash;
    hash.add(utf8(computer_name()));
    const auto identity = file_identity(info);
    hash.add({reinterpret_cast<const char*>(identity.data()), sizeof(identity)});
    std::wstring resolved(512, L'\0');
    auto count = GetFinalPathNameByHandleW(file, resolved.data(), static_cast<DWORD>(resolved.size()), 0);
    if (count >= resolved.size()) {
        resolved.resize(static_cast<size_t>(count) + 1);
        count = GetFinalPathNameByHandleW(file, resolved.data(), static_cast<DWORD>(resolved.size()), 0);
    }
    hash.add(count && count < resolved.size() ? utf8(std::wstring_view(resolved.data(), count)) : utf8(path.native()));
    return hash.digest();
}
Digest staging_key(std::string_view device, const Digest& id, std::uint64_t size, std::wstring_view name) {
    const auto length = encode_number(size);
    const auto fileName = utf8(name);
    return digest_of({device, id, length, fileName});
}
std::wstring staging_name(const Digest& key, bool directory) {
    constexpr std::wstring_view hex = L"0123456789abcdef";
    std::wstring name = L".fw3-";
    for (unsigned char byte : key) {
        name += hex[byte >> 4];
        name += hex[byte & 15];
    }
    return name + (directory ? L".tree" : L".part");
}
// The callback is unregistered before the thread handle can be closed or
// the calling thread reused. Do not cancel unrelated operations on the file.
class ReadCancellation {
    struct Interrupt {
        HANDLE thread;
        void operator()() const noexcept {
            if (thread != INVALID_HANDLE_VALUE) CancelSynchronousIo(thread);
        }
    };
    static HANDLE current(bool needed) noexcept {
        HANDLE thread{};
        return needed && DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(),
            &thread, THREAD_TERMINATE, FALSE, 0) ? thread : INVALID_HANDLE_VALUE;
    }
    File reader_;
    std::stop_callback<Interrupt> cancel_;
public:
    explicit ReadCancellation(std::stop_token stop)
        : reader_(current(stop.stop_possible())), cancel_(stop, Interrupt{reader_}) {}
};

size_t read_file(HANDLE file, Bytes bytes, const std::stop_token& stop = {}) {
    DWORD count = 0;
    if (!ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr)) {
        const auto error = GetLastError();
        if (error == ERROR_OPERATION_ABORTED) check_stop(stop);
        system_error(L"파일을 읽을 수 없습니다.", error);
    }
    return count;
}
void write_file(HANDLE file, Data bytes) {
    DWORD count = 0;
    if (!WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr))
        system_error(L"파일에 쓸 수 없습니다.", GetLastError());
    if (count != bytes.size()) fail(L"파일에 일부만 기록되었습니다.");
}
std::uint64_t file_size(HANDLE file) {
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size)) system_error(L"파일 크기를 읽을 수 없습니다.", GetLastError());
    return static_cast<std::uint64_t>(size.QuadPart);
}
void reset_file(HANDLE file) {
    if (!SetFilePointerEx(file, {}, nullptr, FILE_BEGIN) || !SetEndOfFile(file))
        system_error(L"임시 파일을 초기화할 수 없습니다.", GetLastError());
}
// Only one ordered SHA update can be outstanding. Drain it before either
// the caller's buffer or the spare is released, including on read errors.
class PrefixDigest {
    static void CALLBACK update(PTP_CALLBACK_INSTANCE, void* context, PTP_WORK) noexcept {
        auto& self = *static_cast<PrefixDigest*>(context);
        try {
            self.hash_.add(self.data_);
        } catch (...) {
            self.failure_ = std::current_exception();
        }
    }
    Sha256 hash_;
    std::unique_ptr<char[]> spare_;
    Data data_;
    PTP_WORK work_{};
    std::exception_ptr failure_;

    void wait() {
        if (!work_ || data_.empty()) return;
        WaitForThreadpoolWorkCallbacks(work_, FALSE);
        if (failure_) std::rethrow_exception(failure_);
    }
public:
    explicit PrefixDigest(bool overlap) {
        if (overlap) {
            spare_.reset(new (std::nothrow) char[blockSize]);
            if (spare_) work_ = CreateThreadpoolWork(update, this, nullptr);
        }
    }
    ~PrefixDigest() {
        if (work_) {
            WaitForThreadpoolWorkCallbacks(work_, TRUE);
            CloseThreadpoolWork(work_);
        }
    }
    Bytes next(Bytes buffer) const {
        if (work_ && data_.data() == buffer.data()) return {spare_.get(), blockSize};
        return buffer;
    }
    void add(Data bytes) {
        if (!work_) return hash_.add(bytes);
        wait();
        data_ = bytes;
        SubmitThreadpoolWork(work_);
    }
    Digest finish() {
        wait();
        return hash_.digest();
    }
};

Digest prefix_hash(HANDLE file, std::uint64_t length, Bytes buffer, std::stop_token stop) {
    check_stop(stop);
    PrefixDigest hash(length >= 8 * blockSize && buffer.size() >= blockSize);
    ReadCancellation cancel(stop);
    while (length) {
        check_stop(stop);
        const auto slot = hash.next(buffer);
        const auto size = static_cast<size_t>(std::min<std::uint64_t>(length, slot.size()));
        const auto read = read_file(file, slot.first(size), stop);
        if (!read) fail(L"이어받을 데이터의 길이가 변경되었습니다.");
        hash.add(slot.first(read));
        length -= read;
    }
    const auto result = hash.finish();
    check_stop(stop);
    return result;
}
bool valid_name(std::wstring_view name) {
    if (name.empty() || name.size() > 255 || name.back() == L'.' || name.back() == L' ') return false;
    if (name.size() == 74 && CompareStringOrdinal(name.data(), 5, L".fw3-", 5, TRUE) == CSTR_EQUAL &&
        (CompareStringOrdinal(name.data() + 69, 5, L".part", 5, TRUE) == CSTR_EQUAL ||
         CompareStringOrdinal(name.data() + 69, 5, L".tree", 5, TRUE) == CSTR_EQUAL)) return false;
    for (wchar_t character : name) {
        if (character < 32 || (character >= 0x202a && character <= 0x202e) ||
            (character >= 0x2066 && character <= 0x2069) ||
            std::wstring_view(L"<>:\"/\\|?*").find(character) != std::wstring_view::npos) return false;
    }
    auto base = name.substr(0, name.find(L'.'));
    while (!base.empty() && base.back() == L' ') base.remove_suffix(1);
    // Only the possible device-name lengths need Windows case conversion.
    if (base.size() != 3 && base.size() != 4 && base.size() != 6 && base.size() != 7) return true;
    wchar_t upper[7];
    std::ranges::copy(base, upper);
    if (!CharUpperBuffW(upper, static_cast<DWORD>(base.size()))) return false;
    const std::wstring_view stem(upper, base.size());
    if (stem == L"CON" || stem == L"PRN" || stem == L"AUX" || stem == L"NUL" ||
        stem == L"CONIN$" || stem == L"CONOUT$") return false;
    return !(stem.size() == 4 && (stem.starts_with(L"COM") || stem.starts_with(L"LPT")) &&
             std::wstring_view(L"123456789¹²³").find(stem.back()) != std::wstring_view::npos);
}
struct PublishedPath {
    fs::path path;
    bool renamed;
};

PublishedPath publish(HANDLE file, const fs::path& folder, const fs::path& name, std::stop_token stop,
                      const std::function<void()>& verifyTree = {}) {
    const bool tree = static_cast<bool>(verifyTree);
    if (tree) verifyTree();
    unsigned retries{};
    for (unsigned number = 0; number < 10000; ++number) {
        std::wstring filename = name.native();
        if (number) {
            const auto suffix = tree ? L" (" + std::to_wstring(number) + L")" : L"_" + std::to_wstring(number + 1);
            const auto extension = tree ? std::wstring{} : name.extension().native();
            const auto stem = tree ? name.native() : name.stem().native();
            const auto available = 255 - suffix.size();
            const auto keptExtension = extension.size() < available ? extension.size() : 0;
            auto keptStem = std::min(stem.size(), available - keptExtension);
            if (keptStem && IS_HIGH_SURROGATE(stem[keptStem - 1])) --keptStem;
            filename = stem.substr(0, keptStem) + suffix + extension.substr(0, keptExtension);
        }
        auto final = folder / filename;
        for (;;) {
            check_stop(stop);
            const auto error = rename_without_replacement(file, final);
            if (error == ERROR_SUCCESS) return {std::move(final), number != 0};
            if (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS ||
                (error == ERROR_ACCESS_DENIED && GetFileAttributesW(extended_path(final).c_str()) != INVALID_FILE_ATTRIBUTES))
                break;
            // A reader holding a child open can temporarily prevent directory rename.
            // Keep the same handle and revalidate the complete manifest after each wait.
            if (!tree || retries >= 4 || (error != ERROR_ACCESS_DENIED && error != ERROR_SHARING_VIOLATION))
                system_error(L"받은 파일의 이름을 확정할 수 없습니다.", error);
            StopEvent cancelled(stop);
            if (!cancelled || WaitForSingleObject(cancelled.get(), 16u << retries++) == WAIT_FAILED)
                system_error(L"받은 폴더를 저장할 수 없습니다.", error);
            check_stop(stop);
            verifyTree();
        }
    }
    fail(L"받은 파일에 사용할 이름이 없습니다.");
}

struct TreeItem {
    fs::path path;
    std::uint64_t size{};
    FileIdentity identity{};
    bool directory{};
};

bool tree_order(std::wstring_view a, std::wstring_view b) {
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE)
           == CSTR_LESS_THAN;
}

void require_directory(const fs::path& path) {
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
        fail(L"폴더 전송에는 일반 폴더만 사용할 수 있습니다. 링크와 연결점은 지원되지 않습니다.");
}

void require_exact_tree_name(const fs::path& path) {
    WIN32_FIND_DATAW entry{};
    const HANDLE search = FindFirstFileW(path.c_str(), &entry);
    if (search == INVALID_HANDLE_VALUE) system_error(L"임시 경로를 확인할 수 없습니다.", GetLastError());
    FindClose(search);
    if (path.filename().native() != entry.cFileName)
        fail(L"임시 폴더 안에서 Windows 파일 이름이 충돌했습니다.");
}

bool make_tree_directory(const fs::path& path) {
    if (CreateDirectoryW(path.c_str(), nullptr)) return true;
    const auto error = GetLastError();
    if (error != ERROR_ALREADY_EXISTS)
        system_error(L"폴더 전송에 필요한 디렉터리를 만들 수 없습니다.", error);
    require_directory(path);
    require_exact_tree_name(path);
    return false;
}

void verify_parents(const fs::path& root, const fs::path& relative) {
    auto current = root;
    for (const auto& part : relative.parent_path()) {
        current /= part;
        require_directory(current);
    }
}

BY_HANDLE_FILE_INFORMATION source_info(const File& file, bool tree) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (file.value == INVALID_HANDLE_VALUE) system_error(L"보낼 파일을 열 수 없습니다.", GetLastError());
    if (GetFileType(file) != FILE_TYPE_DISK || !GetFileInformationByHandle(file, &info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (tree && (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)))
        fail(L"일반 파일만 보낼 수 있습니다.");
    return info;
}
std::uint64_t source_size(const BY_HANDLE_FILE_INFORMATION& info) {
    return (static_cast<std::uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
}

struct Tree {
    std::vector<TreeItem> items;
    std::string manifest;
    Digest id{};
    std::uint64_t size{};
};

void add_size(std::uint64_t& total, std::uint64_t size) {
    if (size > static_cast<std::uint64_t>(INT64_MAX) - total) fail(L"폴더 전송 크기 한도를 초과했습니다.");
    total += size;
}

bool local_ntfs(const fs::path& root) {
    wchar_t volume[MAX_PATH]{}, filesystem[16]{};
    return GetVolumePathNameW(root.c_str(), volume, static_cast<DWORD>(std::size(volume))) &&
           GetDriveTypeW(volume) == DRIVE_FIXED &&
           GetVolumeInformationW(volume, nullptr, 0, nullptr, nullptr, nullptr, filesystem,
                                 static_cast<DWORD>(std::size(filesystem))) &&
           std::wstring_view(filesystem) == L"NTFS";
}

FileIdentity file_identity(const FILE_ID_BOTH_DIR_INFO& info, DWORD volume) {
    return {volume, static_cast<DWORD>(info.FileId.HighPart), info.FileId.LowPart,
            static_cast<DWORD>(info.EndOfFile.HighPart), info.EndOfFile.LowPart,
            static_cast<DWORD>(info.LastWriteTime.HighPart), info.LastWriteTime.LowPart,
            static_cast<DWORD>(info.CreationTime.HighPart), info.CreationTime.LowPart};
}

template<class Entry>
bool scan_directory_ids(const fs::path& folder, Bytes buffer, const Entry& entry) {
    const File directory(CreateFileW(folder.c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if (directory.value == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(directory, &info)) return false;
    if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        fail(L"폴더 전송에는 일반 폴더만 사용할 수 있습니다. 링크와 연결점은 지원되지 않습니다.");
    bool started = false;
    for (;;) {
        if (!GetFileInformationByHandleEx(directory, FileIdBothDirectoryInfo, buffer.data(),
                                            static_cast<DWORD>(buffer.size()))) {
            const auto error = GetLastError();
            if (error == ERROR_NO_MORE_FILES || (!started && error == ERROR_FILE_NOT_FOUND)) return true;
            if (!started) return false;
            system_error(L"폴더를 읽을 수 없습니다.", error);
        }
        started = true;
        constexpr auto header = offsetof(FILE_ID_BOTH_DIR_INFO, FileName);
        auto entries = buffer;
        for (;;) {
            if (entries.size() < sizeof(FILE_ID_BOTH_DIR_INFO)) fail(L"Windows 폴더 항목이 잘못되었습니다.");
            const auto& file = *reinterpret_cast<const FILE_ID_BOTH_DIR_INFO*>(entries.data());
            if (file.FileNameLength % sizeof(wchar_t) || file.FileNameLength > entries.size() - header)
                fail(L"Windows 폴더 항목 이름이 잘못되었습니다.");
            entry(std::wstring_view(file.FileName, file.FileNameLength / sizeof(wchar_t)), file.FileAttributes,
                  &file, info.dwVolumeSerialNumber);
            if (!file.NextEntryOffset) break;
            if (file.NextEntryOffset < header + file.FileNameLength || file.NextEntryOffset >= entries.size() ||
                file.NextEntryOffset % alignof(FILE_ID_BOTH_DIR_INFO)) fail(L"Windows 폴더 항목 위치가 잘못되었습니다.");
            entries = entries.subspan(file.NextEntryOffset);
        }
    }
}

void begin_tree_hash(Sha256& hash, std::string_view name) {
    hash.add(encode_number(name.size()));
    hash.add(name);
}

size_t utf8_size(std::wstring_view value) {
    if (value.empty()) return 0;
    const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
                                           static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    if (!count) fail(L"유니코드 텍스트를 변환할 수 없습니다.");
    return static_cast<size_t>(count);
}

size_t tree_record_size(const TreeItem& item, size_t pathBytes) {
    return 1 + Number{}.size() + pathBytes + (item.directory ? 0 : Number{}.size() + sizeof(item.identity));
}

void order_tree_items(std::vector<TreeItem>& items, std::stop_token stop) {
    unsigned comparisons = 0;
    const auto less = [&](const TreeItem& a, const TreeItem& b) {
        if (!(++comparisons % 4096)) check_stop(stop);
        return tree_order(a.path.native(), b.path.native());
    };
    if (!std::ranges::is_sorted(items, less)) std::ranges::sort(items, less);
    check_stop(stop);
}

Tree scan_tree(const fs::path& root, std::string_view name, std::stop_token stop, bool approved) {
    Tree tree;
    size_t manifestBytes = Digest{}.size();
    std::vector<size_t> directories;
    constexpr size_t directoryBufferBytes = 64 * 1024;
    // Approval preflight checks file access individually. The second scan can read NTFS metadata in batches.
    const auto bulk = approved && local_ntfs(root) ? std::make_unique_for_overwrite<char[]>(directoryBufferBytes) : nullptr;
    const auto scan_directory = [&](const fs::path& parent) {
        check_stop(stop);
        const auto folder = parent.empty() ? root : root / parent;
        require_directory(folder);
        const auto append = [&](std::wstring_view filename, DWORD attributes,
                                const FILE_ID_BOTH_DIR_INFO* metadata = nullptr, DWORD volume = 0) {
            check_stop(stop);
            if (filename == L"." || filename == L"..") return;
            if (!valid_name(filename)) fail(L"폴더 안에 보낼 수 없는 Windows 이름이 있습니다.");
            if (attributes & FILE_ATTRIBUTE_REPARSE_POINT)
                fail(L"폴더 안의 링크와 연결점은 보낼 수 없습니다.");
            TreeItem item;
            item.path = parent / filename;
            item.directory = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            if (!item.directory) {
                if (metadata) {
                    item.size = static_cast<std::uint64_t>(metadata->EndOfFile.QuadPart);
                    item.identity = file_identity(*metadata, volume);
                } else {
                    const auto filePath = folder / filename;
                    const File file(CreateFileW(filePath.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                                FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
                    const auto info = source_info(file, true);
                    item.size = source_size(info);
                    item.identity = file_identity(info);
                }
                add_size(tree.size, item.size);
            }
            manifestBytes += tree_record_size(item, utf8_size(item.path.native()));
            if (manifestBytes > maximumManifestBytes || tree.items.size() >= maximumTreeItems)
                fail(L"폴더에 보낼 수 있는 항목 수 또는 경로 크기 한도를 초과했습니다.");
            if (item.directory) directories.push_back(tree.items.size());
            tree.items.push_back(std::move(item));
        };
        if (bulk && scan_directory_ids(folder, {bulk.get(), directoryBufferBytes}, append)) return;
        visit_directory(folder, [&](std::wstring_view name, std::uint32_t attributes, std::uint64_t) {
            append(name, attributes);
        });
    };
    scan_directory({});
    while (!directories.empty()) {
        const auto parent = tree.items[directories.back()].path;
        directories.pop_back();
        scan_directory(parent);
    }

    order_tree_items(tree.items, stop);
    Sha256 seed;
    seed.add(utf8(computer_name()));
    seed.add(utf8(root.native()));
    const auto rootIdentity = seed.digest();
    // Approval only needs the digest. Feed the same wire bytes to SHA-256
    // in chunks, retaining the complete manifest only for the actual send.
    constexpr size_t chunk = 64 * 1024;
    Sha256 hash;
    begin_tree_hash(hash, name);
    tree.manifest.reserve(approved ? manifestBytes : std::min(chunk, manifestBytes));
    tree.manifest.append(rootIdentity.data(), rootIdentity.size());
    const auto append_number = [&](std::uint64_t value) {
        const auto encoded = encode_number(value);
        tree.manifest.append(encoded.data(), encoded.size());
    };
    size_t hashed = 0;
    std::wstring_view previous;
    for (const auto& item : tree.items) {
        check_stop(stop);
        if (!previous.empty() && !tree_order(previous, item.path.native()))
            fail(L"대소문자만 다른 이름이 같은 폴더에 있습니다.");
        previous = item.path.native();
        const auto encodedPath = utf8(previous);
        if (tree.manifest.size() - hashed + tree_record_size(item, encodedPath.size()) > chunk) {
            hash.add(std::string_view(tree.manifest).substr(hashed));
            if (!approved) tree.manifest.clear();
            hashed = tree.manifest.size();
        }
        tree.manifest += item.directory ? 'D' : 'F';
        append_number(encodedPath.size());
        tree.manifest += encodedPath;
        if (!item.directory) {
            append_number(item.size);
            tree.manifest.append(reinterpret_cast<const char*>(item.identity.data()), sizeof(item.identity));
        }
    }
    hash.add(std::string_view(tree.manifest).substr(hashed));
    tree.id = hash.digest();
    if (!approved) return {{}, {}, tree.id, tree.size};
    return tree;
}

Digest tree_id(std::string_view name, std::string_view manifest) {
    Sha256 hash;
    begin_tree_hash(hash, name);
    hash.add(manifest);
    return hash.digest();
}

fs::path tree_relative(std::string_view encoded) {
    if (encoded.size() > 4 * 32767) fail(L"폴더 전송 경로가 너무 깁니다.");
    auto name = wide(encoded);
    if (name.size() > 32767) fail(L"폴더 전송 경로가 너무 깁니다.");
    std::wstring_view remaining(name);
    for (;;) {
        const auto separator = remaining.find(L'\\');
        if (!valid_name(remaining.substr(0, separator))) fail(L"잘못된 폴더 전송 경로입니다.");
        if (separator == std::wstring_view::npos) return fs::path(std::move(name));
        remaining.remove_prefix(separator + 1);
    }
}

std::vector<TreeItem> parse_tree(std::string_view manifest, std::uint64_t expected, std::stop_token stop) {
    std::vector<TreeItem> items;
    if (manifest.size() < Digest{}.size()) fail(L"잘못된 폴더 목록입니다.");
    manifest.remove_prefix(Digest{}.size());
    const auto read = [&](size_t size) {
        if (size > manifest.size()) fail(L"잘못된 폴더 목록입니다.");
        const auto value = manifest.substr(0, size);
        manifest.remove_prefix(size);
        return value;
    };
    std::uint64_t total = 0;
    bool ordered = true;
    while (!manifest.empty()) {
        check_stop(stop);
        if (items.size() >= maximumTreeItems) fail(L"폴더 항목 수 한도를 초과했습니다.");
        const auto kind = read(1).front();
        const auto length = decode_number(read(Number{}.size()));
        if ((kind != 'D' && kind != 'F') || length > manifest.size()) fail(L"잘못된 폴더 목록입니다.");
        TreeItem item;
        item.directory = kind == 'D';
        item.path = tree_relative(read(static_cast<size_t>(length)));
        if (!item.directory) {
            item.size = decode_number(read(Number{}.size()));
            read(sizeof(item.identity));
            add_size(total, item.size);
        }
        if (ordered && !items.empty()) ordered = tree_order(items.back().path.native(), item.path.native());
        items.push_back(std::move(item));
    }
    if (total != expected) fail(L"폴더 전송 크기가 목록과 일치하지 않습니다.");
    // Windows senders already use strict ordinal order. Only build a permutation
    // for other orderings, keeping payload offsets tied to the original order.
    const auto positions = std::views::iota(size_t{}, items.size());
    std::vector<size_t> ordinals;
    const auto pathAt = [&](size_t index) -> std::wstring_view { return items[index].path.native(); };
    if (!ordered) {
        ordinals.assign(positions.begin(), positions.end());
        unsigned comparisons = 0;
        std::ranges::sort(ordinals, [&](size_t left, size_t right) {
            if (!(++comparisons % 4096)) check_stop(stop);
            return tree_order(pathAt(left), pathAt(right));
        });
    }
    const auto indexAt = [&](size_t position) { return ordered ? position : ordinals[position]; };
    size_t cachedParent = items.size();
    for (const auto position : positions) {
        check_stop(stop);
        const auto index = indexAt(position);
        const auto path = pathAt(index);
        if (!ordered && position && !tree_order(pathAt(indexAt(position - 1)), path))
            fail(L"폴더 목록에 중복된 경로가 있습니다.");
        // tree_relative has already validated every component and separator.
        const auto slash = path.rfind(L'\\');
        if (slash == path.npos) continue;
        const auto parent = path.substr(0, slash);
        if (cachedParent == items.size() || pathAt(cachedParent) != parent) {
            const auto found = std::ranges::lower_bound(positions, parent, tree_order,
                [&](size_t pos) { return pathAt(indexAt(pos)); });
            cachedParent = found == positions.end() ? items.size() : indexAt(*found);
        }
        // Even siblings in the sorted view may precede their parent on the wire.
        if (cachedParent >= index || !items[cachedParent].directory || pathAt(cachedParent) != parent)
            fail(L"폴더 목록에서 앞서 선언한 상위 디렉터리를 찾을 수 없습니다.");
    }
    return items;
}

struct Meter {
    const Progress& progress;
    std::uint64_t total;
    std::wstring_view file{};
    Clock::time_point started{}, updated{}, sampled{};
    std::uint64_t transferred{}, lastSample{};
    double recent{};

    bool due(Clock::time_point now) const noexcept { return now - updated >= 100ms; }

    void update(std::uint64_t done, size_t bytes = 0, bool complete = false, Clock::time_point at = {}) {
        if (!progress) return;
        transferred += bytes;
        const auto now = at == Clock::time_point{} ? Clock::now() : at;
        if (started == Clock::time_point{}) started = sampled = now;
        if (!complete && !due(now)) return;
        updated = now;
        const auto seconds = [](Clock::duration elapsed) {
            return std::chrono::duration<double>(elapsed).count();
        };
        const auto interval = seconds(now - sampled);
        if (interval >= .4 || (complete && transferred > lastSample)) {
            recent = interval > 0 ? static_cast<double>(transferred - lastSample) / interval : 0;
            sampled = now;
            lastSample = transferred;
        }
        const auto elapsed = seconds(now - started);
        progress({std::wstring(file), done, total, transferred, recent,
                  elapsed > 0 ? static_cast<double>(transferred) / elapsed : 0, elapsed, complete});
    }
};

struct PayloadBuffer {
    Bytes for_payload(std::uint64_t size) {
        const auto count = static_cast<size_t>(std::min<std::uint64_t>(size, blockSize));
        if (count > capacity) {
            const auto next = std::max(count, std::min(capacity * 2, blockSize));
            storage = std::make_unique_for_overwrite<char[]>(next);
            capacity = next;
        }
        return {storage.get(), count};
    }

    std::unique_ptr<char[]> storage;
    size_t capacity{};
};

std::uint64_t negotiate_offset(Stream& stream, const File& file, std::uint64_t total,
                               PayloadBuffer& scratch, std::stop_token stop) {
    auto offset = file_size(file);
    if (offset > total) {
        reset_file(file);
        offset = 0;
    }
    stream.write_number(offset);
    if (offset) {
        stream.write(prefix_hash(file, offset, scratch.for_payload(offset), stop));
        const char action = stream.get(resumeTime);
        if (action == 'R') {
            reset_file(file);
            offset = 0;
        } else if (action != 'C') {
            fail(L"잘못된 이어받기 응답입니다.");
        }
    }
    return offset;
}

// Serialize disk writes but allow the next TLS block to arrive while a slow
// write finishes. Never lend a Schannel view to a worker. At most one extra
// owned block exists, only for this file, and no work survives its handle.
class PayloadWriter {
public:
    PayloadWriter(Stream& stream, HANDLE file) : stream_(stream), file_(file) {}
    PayloadWriter(const PayloadWriter&) = delete;
    ~PayloadWriter() {
        if (worker_.joinable()) {
            if (pending_) finished_.acquire();
            pending_ = 0;
            ready_.release();
            worker_.join();
        }
    }

    void finish() {
        if (!pending_) return;
        finished_.acquire();
        pending_ = 0;
        if (failure_) std::rethrow_exception(failure_);
    }

    size_t write(Data block, PayloadBuffer& scratch, std::uint64_t remaining) {
        finish();
        if (remaining < blockSize || block.size() < blockSize / 4 || block.data() != scratch.storage.get()) {
            write_file(file_, block);
        } else if (worker_.joinable()) {
            std::swap(owned_, scratch);
            pending_ = block.size();
            ready_.release();
        } else {
            const auto start = Clock::now();
            write_file(file_, block);
            if (remaining >= 16 * blockSize && Clock::now() - start >= 2ms) {
                try { worker_ = std::thread([this] { run(); }); }
                catch (const std::system_error&) { /* Continue with ordered synchronous writes. */ }
            }
        }
        return pending_;
    }

private:
    void run() noexcept {
        for (;;) {
            ready_.acquire();
            if (!pending_) return;
            try {
                write_file(file_, {owned_.storage.get(), pending_});
            } catch (...) {
                failure_ = std::current_exception();
                stream_.abort_receive();
            }
            finished_.release();
        }
    }

    Stream& stream_;
    HANDLE file_;
    PayloadBuffer owned_;
    std::binary_semaphore ready_{0}, finished_{0};
    std::thread worker_;
    size_t pending_{};
    std::exception_ptr failure_;
};

void flush_payload(HANDLE file) {
    if (!FlushFileBuffers(file))
        system_error(L"받은 파일을 디스크에 저장할 수 없습니다.", GetLastError());
}

// A fresh tree already has a window of zero offsets. Overlap only slow
// flushes, keeping at most two exclusive handles until their writes settle.
class FolderFlush {
    struct Slot {
        FolderFlush* owner{};
        HANDLE file{INVALID_HANDLE_VALUE};
        PTP_WORK work{};
        void wait() {
            if (work) WaitForThreadpoolWorkCallbacks(work, FALSE);
        }
        ~Slot() {
            if (work) CloseThreadpoolWork(work);
        }
    };
    static void CALLBACK run(PTP_CALLBACK_INSTANCE, void* context, PTP_WORK) noexcept {
        auto& slot = *static_cast<Slot*>(context);
        if (!FlushFileBuffers(slot.file)) {
            const DWORD code = GetLastError();
            DWORD expected = ERROR_SUCCESS;
            if (slot.owner->failure_.compare_exchange_strong(expected, code ? code : ERROR_WRITE_FAULT))
                slot.owner->stream_.abort_receive();
        }
        CloseHandle(slot.file);
    }
    void wait() {
        for (auto& slot : slots_) slot.wait();
    }
    void check() const {
        if (const DWORD code = failure_.load())
            system_error(L"받은 파일을 디스크에 저장할 수 없습니다.", code);
    }
    Stream& stream_;
    std::atomic<DWORD> failure_{};
    Slot slots_[2];
    size_t remaining_, next_{};
    bool slow_{}, parallel_{};
public:
    FolderFlush(Stream& stream, size_t count) : stream_(stream), remaining_(count) {}
    ~FolderFlush() { wait(); }
    void submit(File& file) {
        if (!parallel_) {
            if (remaining_ <= 8) return flush_payload(file);
            --remaining_;
            const auto start = Clock::now();
            flush_payload(file);
            const bool slow = Clock::now() - start >= 1ms;
            parallel_ = slow && slow_;
            slow_ = slow;
            return;
        }
        auto& slot = slots_[next_++ % 2];
        slot.wait();
        check();
        if (!slot.work) {
            slot.owner = this;
            slot.work = CreateThreadpoolWork(run, &slot, nullptr);
            if (!slot.work) {
                finish();
                remaining_ = 0;
                parallel_ = false;
                flush_payload(file);
                return;
            }
        }
        slot.file = std::exchange(file.value, INVALID_HANDLE_VALUE);
        SubmitThreadpoolWork(slot.work);
    }
    void finish() {
        wait();
        check();
    }
};

std::uint64_t receive_payload(Stream& stream, File& file, std::uint64_t total, PayloadBuffer& scratch,
                              std::stop_token stop, Meter& meter, std::uint64_t previous, FolderFlush* announcedFile = nullptr) {
    const auto offset = announcedFile ? 0 : negotiate_offset(stream, file, total, scratch, stop);
    PayloadWriter writer(stream, file);
    auto done = offset, committed = offset;
    meter.update(previous + done);
    while (done < total) {
        const auto limit = static_cast<size_t>(std::min<std::uint64_t>(total - done, blockSize));
        Data block;
        try {
            block = stream.read_tls_view(limit);
            if (block.size() < limit && (!meter.progress || !meter.due(Clock::now()))) {
                const auto buffer = scratch.for_payload(limit);
                std::memcpy(buffer.data(), block.data(), block.size());
                block = buffer.first(block.size());
                do {
                    const auto received = stream.read_some(buffer.subspan(block.size()));
                    block = buffer.first(block.size() + received);
                } while (block.size() < limit && (!meter.progress || !meter.due(Clock::now())));
            }
        } catch (const Error&) {
            // Preserve only a contiguous prefix. A disk error takes precedence
            // over cancellation or a disconnect triggered by the failed write.
            writer.finish();
            if (!block.empty()) write_file(file, block);
            throw;
        }
        done += block.size();
        const auto saved = done - writer.write(block, scratch, total - done);
        if (saved != committed) meter.update(previous + saved, static_cast<size_t>(saved - committed));
        committed = saved;
    }
    writer.finish();
    check_stop(stop);
    if (announcedFile) announcedFile->submit(file);
    else flush_payload(file);
    return offset;
}

// Read one block ahead only after sustained slow reads. Only the sender
// touches the TLS connection, rate limiter, progress and pause controls.
class PayloadReader {
    HANDLE file_;
    Bytes primary_, pending_;
    std::unique_ptr<char[]> spare_;
    std::stop_token stop_;
    std::exception_ptr failure_;
    std::counting_semaphore<2> start_{0};
    std::binary_semaphore ready_{0};
    std::jthread worker_;
    bool slow_{}, tried_{};

    size_t read(Bytes bytes) const {
        check_stop(stop_);
        const auto count = read_file(file_, bytes, stop_);
        if (!count) fail(L"보내는 중에 원본 파일의 길이가 변경되었습니다.");
        return count;
    }
    void run(std::stop_token closing) noexcept {
        ReadCancellation cancel(stop_), abort(closing);
        for (;;) {
            start_.acquire();
            if (closing.stop_requested()) return;
            try {
                pending_ = pending_.first(read(pending_));
            } catch (...) {
                failure_ = std::current_exception();
            }
            ready_.release();
        }
    }
public:
    PayloadReader(HANDLE file, Bytes buffer, std::stop_token stop)
        : file_(file), primary_(buffer), stop_(stop) {}
    ~PayloadReader() {
        if (!worker_.joinable()) return;
        worker_.request_stop();
        // The request may not have been picked up yet.
        start_.release();
        worker_.join();
    }
    Data next(std::uint64_t remaining) {
        Bytes current;
        if (worker_.joinable()) {
            ready_.acquire();
            if (failure_) std::rethrow_exception(failure_);
            current = pending_;
        } else {
            const auto size = static_cast<size_t>(std::min<std::uint64_t>(remaining, primary_.size()));
            const auto before = Clock::now();
            {
                std::optional<ReadCancellation> cancel;
                if (size >= 64 * 1024) cancel.emplace(stop_);
                current = primary_.first(read(primary_.first(size)));
            }
            const bool slow = Clock::now() - before >= 1ms;
            if (slow && slow_ && !tried_ && remaining >= 4 * primary_.size()) {
                tried_ = true;
                spare_.reset(new (std::nothrow) char[primary_.size()]);
                if (spare_) {
                    try { worker_ = std::jthread([this](std::stop_token token) { run(token); }); }
                    catch (const std::system_error&) { spare_.reset(); }
                }
            }
            slow_ = slow;
        }
        remaining -= current.size();
        if (remaining && worker_.joinable()) {
            const auto size = static_cast<size_t>(std::min<std::uint64_t>(remaining, primary_.size()));
            pending_ = current.data() == primary_.data() ? Bytes(spare_.get(), size) : primary_.first(size);
            start_.release();
        }
        return current;
    }
};

std::uint64_t send_payload(Stream& stream, const File& file, std::uint64_t total, Bytes buffer,
                           const Control& control, Meter& meter, std::uint64_t previous,
                           std::uint64_t bytesPerSecond) {
    const auto stop = control.token();
    auto offset = stream.read_number();
    if (offset > total) fail(L"상대 PC가 잘못된 이어받기 위치를 보냈습니다.");
    if (offset) {
        const auto local = prefix_hash(file, offset, buffer, stop);
        Digest remote{};
        stream.read(remote, resumeTime);
        if (local == remote) {
            stream.put('C');
        } else {
            if (!SetFilePointerEx(file, {}, nullptr, FILE_BEGIN))
                system_error(L"원본 파일의 처음으로 이동할 수 없습니다.", GetLastError());
            stream.put('R');
            offset = 0;
        }
    }
    auto done = offset;
    meter.update(previous + done);
    if (done == total) return offset;
    // Spread capped traffic across a frame interval instead of releasing 125 ms at once.
    const auto block = bytesPerSecond ? std::clamp<std::uint64_t>(bytesPerSecond / 125, 1, buffer.size()) : buffer.size();
    // Limit each read to eight pacing intervals. Keep each socket write
    // separately charged even when one disk read supplies several writes.
    const auto readSize = static_cast<size_t>(std::min<std::uint64_t>(buffer.size(), block * 8));
    PayloadReader reader(file, buffer.first(readSize), stop);
    while (done < total) {
        control.wait();
        check_stop(stop);
        auto data = reader.next(total - done);
        check_stop(stop);
        while (!data.empty()) {
            const auto count = static_cast<size_t>(std::min<std::uint64_t>(data.size(), block));
            if (bytesPerSecond) control.pace(count, bytesPerSecond);
            stream.write(data.first(count));
            data = data.subspan(count);
            done += count;
            meter.update(previous + done, count);
        }
    }
    return offset;
}

void require_staging_file(const File& file) {
    if (file.value == INVALID_HANDLE_VALUE) system_error(L"임시 파일을 열 수 없습니다.", GetLastError());
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file, &info) || info.nNumberOfLinks != 1 ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)))
        fail(L"임시 파일이 일반 파일이 아닙니다.");
}

void verify_staging_tree(const fs::path& staging, const std::vector<TreeItem>& items, std::stop_token stop) {
    std::unordered_map<std::wstring_view, const TreeItem*> expected;
    expected.reserve(items.size());
    for (const auto& item : items) {
        check_stop(stop);
        expected.emplace(item.path.native(), &item);
    }
    std::vector<const TreeItem*> folders{nullptr};
    std::wstring relative;
    while (!folders.empty()) {
        check_stop(stop);
        const auto* folder = folders.back();
        folders.pop_back();
        const auto path = folder ? staging / folder->path : staging;
        require_directory(path);
        relative.clear();
        if (folder) {
            relative = folder->path.native();
            relative.push_back(L'\\');
        }
        const auto prefixLength = relative.size();
        visit_directory(path, [&](std::wstring_view name, std::uint32_t attributes, std::uint64_t size) {
            check_stop(stop);
            relative.resize(prefixLength);
            relative.append(name);
            const auto match = expected.find(relative);
            const bool directory = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            if (match == expected.end() || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
                directory != match->second->directory || (!directory && size != match->second->size))
                fail(L"임시 폴더의 내용이 전송 목록과 일치하지 않습니다.");
            if (directory) folders.push_back(match->second);
            expected.erase(match);
        });
    }
    if (!expected.empty()) fail(L"수신한 임시 폴더에 전송 목록의 항목이 없습니다.");
}

struct RetainedPayloadBuffer {
    PayloadBuffer payload;
    Clock::time_point deadline{};
};

// The first file was created by OPEN_ALWAYS. Probe only siblings under the
// parent already checked for this item. A probe is never permission to open
// an existing file: every advertised successor must later pass CREATE_NEW.
FolderOffsets<char> missing_siblings(const fs::path& staging, std::span<const TreeItem> run,
                                    std::stop_token stop) {
    const auto parent = run.front().path.parent_path();
    size_t count = 1;
    while (count < run.size() && count < FolderOffsets<char>::window) {
        check_stop(stop);
        const auto& next = run[count];
        if (next.directory || next.path.parent_path() != parent) break;
        const auto path = staging / next.path;
        if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES || GetLastError() != ERROR_FILE_NOT_FOUND)
            break;
        ++count;
    }
    return FolderOffsets<char>(count);
}

Result receive_tree(Stream& stream, const fs::path& folder, const Offer& offer, const Digest& id,
                    std::stop_token stop, Meter& meter, PayloadBuffer& buffer) {
    const auto& name = offer.name;
    const auto total = offer.size;
    const auto items = [&] {
        const auto length = stream.read_number();
        if (length < Digest{}.size() || length > maximumManifestBytes) fail(L"잘못된 폴더 목록 크기입니다.");
        std::string manifest(static_cast<size_t>(length), '\0');
        stream.read(manifest);
        if (tree_id(utf8(name), manifest) != id) fail(L"폴더 목록의 무결성이 일치하지 않습니다.");
        return parse_tree(manifest, total, stop);
    }();
    const auto staging = extended_path(folder / staging_name(staging_key(offer.deviceId, id, total, name), true));
    const bool fresh = make_tree_directory(staging);
    const File tree(CreateFileW(staging.c_str(), DELETE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if (tree.value == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(tree, &info) ||
        !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        fail(L"폴더를 저장할 임시 디렉터리를 열 수 없습니다.");

    const size_t freshFiles = fresh ? std::ranges::count(items, false, &TreeItem::directory) : 0;
    FolderOffsets<char> offsets(freshFiles);
    FolderFlush flushes(stream, freshFiles);
    stream.write(offsets.initial());
    meter.update(0);
    std::uint64_t done = 0, resumed = 0;
    try {
        for (size_t index = 0; index < items.size(); ++index) {
            const auto& item = items[index];
            check_stop(stop);
            verify_parents(staging, item.path);
            const auto path = staging / item.path;
            if (item.directory) {
                if (!make_tree_directory(path) && fresh) fail(L"임시 폴더에 이미 같은 이름의 디렉터리가 있습니다.");
                continue;
            }
            const bool exclusive = offsets.announced();
            File file(CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                    exclusive ? CREATE_NEW : OPEN_ALWAYS,
                                    FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
            const bool existing = !exclusive && GetLastError() == ERROR_ALREADY_EXISTS;
            require_staging_file(file);
            if (existing) {
                require_exact_tree_name(path);
            } else if (!exclusive) {
                offsets = missing_siblings(staging, std::span(items).subspan(index), stop);
                stream.write(offsets.initial().subspan(1)); // 'M' already sent
            }
            meter.file = item.path.native();
            resumed += receive_payload(stream, file, item.size, buffer, stop, meter, done, existing ? nullptr : &flushes);
            done += item.size;
            if (const auto refill = offsets.advance(); !refill.empty()) stream.write(refill);
        }
    } catch (const Error&) {
        flushes.finish(); // Report a failed flush before a resulting socket cancellation.
        throw;
    }
    flushes.finish();
    meter.file = name;
    auto published = publish(tree, folder, name, stop, [&] { verify_staging_tree(staging, items, stop); });
    return {std::move(published.path), total, resumed, published.renamed};
}

Result receive_file(Stream& stream, const fs::path& folder, const Offer& offer, const Digest& id,
                    std::stop_token stop, Meter& meter, PayloadBuffer& buffer) {
    const auto& name = offer.name;
    const auto total = offer.size;
    const auto staging = extended_path(folder / staging_name(staging_key(offer.deviceId, id, total, name), false));
    File file(CreateFileW(staging.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr, OPEN_ALWAYS,
                          FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    require_staging_file(file);
    const auto offset = receive_payload(stream, file, total, buffer, stop, meter, 0);
    check_stop(stop);
    auto published = publish(file, folder, name, stop);
    return {std::move(published.path), total, offset, published.renamed};
}

bool unavailable_error(int error) {
    return error == WSAECONNREFUSED || error == WSAETIMEDOUT || error == WSAEHOSTUNREACH ||
           error == WSAENETUNREACH || error == WSAEHOSTDOWN || error == WSAENETDOWN;
}
[[noreturn]] void connect_error(int error) {
    throw Error{L"상대 PC에 연결할 수 없습니다. (" + std::to_wstring(error) + L")", unavailable_error(error)};
}

struct SocketBinding {
    sockaddr_in local;
    ULONG interfaceIndex;
    ConnectionPath path;
    std::shared_ptr<const std::atomic_bool> active;
};

SocketBinding wifi_direct_binding(const WifiDirectEndpoint& direct, const sockaddr_in& target) {
    if (!direct.usable() || !direct.interfaceIndex) throw Error{L"Wi-Fi Direct 인터페이스를 사용할 수 없습니다.", true};
    auto source = endpoint(INADDR_ANY, 0);
    IN_ADDR remote{};
    if (InetPtonW(AF_INET, direct.local.c_str(), &source.sin_addr) != 1 ||
        InetPtonW(AF_INET, direct.remote.c_str(), &remote) != 1 || remote.s_addr != target.sin_addr.s_addr)
        throw Error{L"Wi-Fi Direct 연결 주소를 확인할 수 없습니다.", true};
    MIB_UNICASTIPADDRESS_ROW row{};
    InitializeUnicastIpAddressEntry(&row);
    row.InterfaceIndex = direct.interfaceIndex;
    row.Address.Ipv4 = source;
    if (GetUnicastIpAddressEntry(&row) != NO_ERROR || !row.OnLinkPrefixLength || row.OnLinkPrefixLength > 32 ||
        (row.DadState != IpDadStatePreferred && row.DadState != IpDadStateDeprecated))
        throw Error{L"Wi-Fi Direct 인터페이스를 사용할 수 없습니다.", true};
    const auto mask = htonl(0xffffffffUL << (32 - row.OnLinkPrefixLength));
    if ((source.sin_addr.s_addr ^ remote.s_addr) & mask)
        throw Error{L"Wi-Fi Direct 연결 주소를 확인할 수 없습니다.", true};
    return {source, direct.interfaceIndex, ConnectionPath::wifiDirect, direct.active};
}

SocketBinding ethernet_binding(const sockaddr_in& target) {
    const auto networks = read_subnets(true).value_or(std::vector<Subnet>{});
    const Subnet* best = nullptr;
    for (const auto& network : networks) {
        if (!network.ethernetIndex || ((network.address ^ target.sin_addr.s_addr) & network.mask)) continue;
        const auto prefix = std::popcount(network.mask);
        if (!best || prefix > std::popcount(best->mask) ||
            (prefix == std::popcount(best->mask) && network.metric < best->metric))
            best = &network;
    }
    if (!best) throw Error{L"같은 유선 IPv4 서브넷에서 연결할 수 없습니다. 이더넷 연결과 상대 기기의 주소를 확인하세요.", true};
    return {endpoint(best->address, 0), best->ethernetIndex, ConnectionPath::ethernet, {}};
}

bool select_unicast_interface(SOCKET socket, ULONG interfaceIndex) {
    const auto index = htonl(interfaceIndex);
    return setsockopt(socket, IPPROTO_IP, IP_UNICAST_IF,
                      reinterpret_cast<const char*>(&index), sizeof(index)) == 0;
}

bool use_accepted_ethernet(SOCKET socket) {
    sockaddr_in6 local{};
    int length = sizeof(local);
    if (getsockname(socket, reinterpret_cast<sockaddr*>(&local), &length) != 0 ||
        local.sin6_family != AF_INET6 || !IN6_IS_ADDR_V4MAPPED(&local.sin6_addr)) return false;
    ULONG address{};
    std::memcpy(&address, local.sin6_addr.u.Byte + 12, sizeof(address));
    const auto networks = read_subnets(true);
    if (!networks) return false;
    const auto match = std::ranges::find_if(*networks, [address](const Subnet& network) {
        return network.ethernetIndex && network.address == address;
    });
    return match != networks->end() && select_unicast_interface(socket, match->ethernetIndex);
}

template<class Address>
std::unique_ptr<Socket> connect_peer(const Address& target, std::stop_token stop, const Control* data,
                                     const SocketBinding* binding = nullptr) {
    check_stop(stop);
    if (binding && binding->active && !binding->active->load())
        throw Error{L"Wi-Fi Direct 연결이 끊겼습니다.", true};
    auto socket = std::make_unique<Socket>(SOCK_STREAM, sizeof(Address) == sizeof(sockaddr_in6) ? AF_INET6 : AF_INET);
    // Windows negotiates LEDBAT at connect time. Keep control and remote input sockets at normal priority.
    if (data && data->remote_active()) {
        PRIORITY_HINT hint = IoPriorityHintVeryLow;
        DWORD returned{};
        WSAIoctl(*socket, SIO_SET_PRIORITY_HINT, &hint, sizeof(hint), nullptr, 0, &returned, nullptr, nullptr);
    }
    if (binding &&
        (!select_unicast_interface(*socket, binding->interfaceIndex) ||
         bind(*socket, reinterpret_cast<const sockaddr*>(&binding->local), sizeof(binding->local)) != 0)) {
        throw Error{binding->path == ConnectionPath::ethernet ? L"유선 인터페이스를 사용할 수 없습니다."
                                                             : L"Wi-Fi Direct 인터페이스를 사용할 수 없습니다.", true};
    }
    if (data) {
        configure_transfer(*socket);
    } else {
        const BOOL noDelay = TRUE;
        setsockopt(*socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));
    }
    Incoming connecting(*socket, FD_CONNECT);
    if (connect(*socket, reinterpret_cast<const sockaddr*>(&target), sizeof(target)) == SOCKET_ERROR) {
        const auto error = WSAGetLastError();
        if (error != WSAEWOULDBLOCK) connect_error(error);
        WSANETWORKEVENTS notifications{};
        if (!connecting.next_event(stop, WSA_INVALID_EVENT, 4000, &notifications)) {
            check_stop(stop);
            throw Error{L"상대 PC에 연결할 수 없습니다. 응답 시간이 초과되었습니다.", true};
        }
        if (const auto status = notifications.iErrorCode[FD_CONNECT_BIT]; status) connect_error(status);
    }
    return socket;
}

std::optional<Peer> query_peer(const sockaddr_in& target, std::stop_token stop) {
    Socket query(SOCK_DGRAM);
    Incoming replies(query, FD_READ);
    for (int attempt = 0; attempt < 3; ++attempt) {
        check_stop(stop);
        udp_write(query, deviceProbe, target);
        const auto deadline = Clock::now() + 250ms;
        while (replies.wait_for_traffic(FD_READ, deadline, stop) == 1) {
            sockaddr_in remote{};
            std::array<char, 512> buffer{};
            const auto count = udp_read(query, buffer, remote);
            if (count <= 0 || remote.sin_addr.s_addr != target.sin_addr.s_addr || remote.sin_port != target.sin_port)
                continue;
            const std::string_view message(buffer.data(), count);
            if (message.starts_with(versionReply)) {
                if (auto peer = presence_peer(message, remote)) return peer;
            }
        }
    }
    return {};
}

using Header = std::array<char, plannedFile.size()>;
struct WaitingConnection {
    std::unique_ptr<Socket> socket;
    sockaddr_in remote{};
    std::optional<Header> header;
    std::unique_ptr<Stream> secured;

    std::string_view protocol(Stream& stream) {
        if (!stream.protected_stream()) stream.protect(true, {}, false);
        if (!header) stream.read_until(header.emplace(), Clock::now() + 8s);
        return {header->data(), header->size()};
    }
};

class WaitingConnections {
public:
    void push(WaitingConnection connection, Clock::time_point now = Clock::now()) {
        expire(now);
        if (entries_.size() < 4) entries_.push_back({std::move(connection), now + stalled});
    }

    WaitingConnection take(Clock::time_point now = Clock::now()) {
        expire(now);
        if (entries_.empty()) return {};
        auto connection = std::move(entries_.front().connection);
        entries_.pop_front();
        return connection;
    }

private:
    struct Entry {
        WaitingConnection connection;
        Clock::time_point expires;
    };

    void expire(Clock::time_point now) {
        while (!entries_.empty() && entries_.front().expires <= now) entries_.pop_front();
    }

    std::deque<Entry> entries_;
};

WaitingConnection take_connection(SOCKET listener) {
    WaitingConnection item;
    int length = sizeof(item.remote);
    Socket accepted(accept(listener, reinterpret_cast<sockaddr*>(&item.remote), &length));
    if (accepted.value != INVALID_SOCKET) item.socket = std::make_unique<Socket>(std::move(accepted));
    return item;
}

FileChannel accept_control(SOCKET listener, Incoming& connections, const sockaddr_in& remote, const Session& key,
                           std::stop_token stop, WaitingConnections& waiting, const DeviceKey& device,
                           std::string_view peer, const RelayFileRoute* route) {
    if (route) {
        auto channel = open_relay_file(*route, stop, true);
        Header magic{};
        channel.stream->read_until(magic, Clock::now() + 4s);
        if (std::string_view(magic.data(), magic.size()) != controlSignature)
            fail(L"잘못된 전송 제어 요청입니다.");
        verify_control(*channel.stream, device, peer, key);
        return channel;
    }
    const auto deadline = Clock::now() + 8s;
    while (connections.wait_for_traffic(FD_ACCEPT, deadline, stop) == 1) {
        auto next = take_connection(listener);
        if (!next.socket) continue;
        if (next.remote.sin_addr.s_addr != remote.sin_addr.s_addr) {
            waiting.push(std::move(next));
            continue;
        }
        const BOOL noDelay = TRUE;
        setsockopt(*next.socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));
        Header magic{};
        try {
            nonblocking(*next.socket);
            next.secured = std::make_unique<Stream>(*next.socket, stop);
            next.secured->protect(true, {}, false);
            next.secured->read_until(magic, deadline);
            if (std::string_view(magic.data(), magic.size()) == controlSignature) {
                verify_control(*next.secured, device, peer, key);
                return {std::move(next.socket), std::move(next.secured)};
            }
        } catch (const Error&) {
            check_stop(stop);
            continue;
        }
        next.header = magic;
        waiting.push(std::move(next));
    }
    check_stop(stop);
    fail(L"전송 제어 채널에 연결할 수 없습니다.");
}

constexpr size_t planItemHeaderSize = Digest{}.size() + 1 + Number{}.size() * 2;

struct PlannedItem {
    Digest id{};
    std::wstring name;
    std::uint64_t size{};
};

struct TransferPermit {
    Digest requestDigest;
    std::string deviceId;
    std::wstring sender;
    Clock::time_point expires;
    std::vector<bool> selected;
    char selectedStatus;
    std::vector<bool> directories;
    std::optional<std::unordered_map<size_t, PlannedItem>> pending;

    std::string selection_reply() const {
        std::string reply(selected.size(), 'N');
        for (size_t index = 0; index < selected.size(); ++index) {
            if (selected[index]) reply[index] = selectedStatus;
        }
        return reply;
    }
};
using TransferPermits = std::unordered_map<std::string, TransferPermit>;

DWORD expire_permits(TransferPermits& permits, RetainedPayloadBuffer& retained, Clock::time_point now) {
    auto next = Clock::time_point::max();
    bool pending = false;
    for (auto it = permits.begin(); it != permits.end();) {
        if (it->second.expires <= now) {
            it = permits.erase(it);
            continue;
        }
        next = std::min(next, it->second.expires);
        pending |= it->second.pending.has_value();
        ++it;
    }
    if (!pending || now >= retained.deadline) retained = {};
    if (retained.payload.storage) next = std::min(next, retained.deadline);
    if (next == Clock::time_point::max()) return WSA_INFINITE;
    return static_cast<DWORD>(std::chrono::ceil<std::chrono::milliseconds>(next - now).count());
}

struct PermitActivity {
    TransferPermit* permit{};
    ~PermitActivity() {
        if (permit) permit->expires = Clock::now() + 30min;
    }
};

std::string_view take_field(std::string_view& payload, size_t count) {
    if (count > payload.size()) fail(L"전송 요청 정보가 잘못되었습니다.");
    const auto field = payload.substr(0, count);
    payload.remove_prefix(count);
    return field;
}

std::uint64_t staged_bytes(const WIN32_FILE_ATTRIBUTE_DATA& info) {
    return (static_cast<std::uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
}

std::uint64_t remaining_bytes(const fs::path& folder, std::uint64_t size, bool directory,
                              const Digest& key, std::stop_token stop) {
    check_stop(stop);
    const auto staging = extended_path(folder / staging_name(key, directory));
    if (!directory) {
        WIN32_FILE_ATTRIBUTE_DATA info{};
        if (!GetFileAttributesExW(staging.c_str(), GetFileExInfoStandard, &info) ||
            (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) return size;
        const auto bytes = staged_bytes(info);
        return bytes <= size ? size - bytes : size;
    }
    const auto root = GetFileAttributesW(staging.c_str());
    if (root == INVALID_FILE_ATTRIBUTES || !(root & FILE_ATTRIBUTE_DIRECTORY) ||
        (root & FILE_ATTRIBUTE_REPARSE_POINT)) return size;
    std::uint64_t remaining = size;
    std::error_code error;
    fs::recursive_directory_iterator item(staging, fs::directory_options::skip_permission_denied, error), end;
    while (!error && item != end && remaining) {
        check_stop(stop);
        WIN32_FILE_ATTRIBUTE_DATA info{};
        if (!GetFileAttributesExW(item->path().c_str(), GetFileExInfoStandard, &info) ||
            (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            item.disable_recursion_pending();
        else if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            remaining -= std::min(remaining, staged_bytes(info));
        item.increment(error);
    }
    return error ? size : remaining;
}

std::uint64_t free_receive_space(const fs::path& folder) {
    ULARGE_INTEGER available{};
    if (!GetDiskFreeSpaceExW(extended_path(folder).c_str(), &available, nullptr, nullptr))
        system_error(L"받은 폴더의 여유 공간을 확인할 수 없습니다.", GetLastError());
    return available.QuadPart;
}

bool batch_fits(const fs::path& folder, const BatchOffer& batch, std::span<const Digest> ids,
                const std::vector<bool>& selected, std::uint64_t available, std::stop_token stop) {
    const auto& offers = batch.items;
    auto budget = available;
    size_t index = 0;
    for (; index < selected.size(); ++index) {
        if (!selected[index]) continue;
        if (offers[index].size > budget) break;
        budget -= offers[index].size;
    }
    if (index == selected.size()) return true;
    // Existing partials matter only when the complete files would exceed available space.
    std::set<std::pair<Digest, bool>> counted;
    for (index = 0; index < selected.size(); ++index) {
        if (!selected[index]) continue;
        check_stop(stop);
        const auto& offer = offers[index];
        if (!offer.size) continue;
        const auto key = staging_key(batch.deviceId, ids[index], offer.size, offer.name);
        const auto bytes = counted.emplace(key, offer.directory).second ?
            remaining_bytes(folder, offer.size, offer.directory, key, stop) : offer.size;
        if (bytes > available) return false;
        available -= bytes;
    }
    return true;
}

void receive_plan(Stream& stream, const fs::path& folder, const sockaddr_in& remote, std::stop_token stop,
                  const Receiver& callbacks, const DeviceKey& device, TransferPermits& permits) {
    auto request = read_auth(stream, device, maximumManifestBytes);
    std::string_view entries(request.payload);
    const std::string token(take_field(entries, Session{}.size()));
    const auto senderSize = decode_number(take_field(entries, Number{}.size()));
    if (!senderSize || senderSize > maximumPcName * 4) fail(L"보내는 PC 이름이 올바르지 않습니다.");
    const auto sender = wide(take_field(entries, static_cast<size_t>(senderSize)));
    if (!valid_pc_name(sender)) fail(L"보내는 PC 이름이 올바르지 않습니다.");
    const auto count = decode_number(take_field(entries, Number{}.size()));
    if (!count || count > entries.size() / (planItemHeaderSize + 1)) fail(L"전송 항목 수가 잘못되었습니다.");
    const auto requestDigest = digest_of({request.payload});
    const auto deviceId = fingerprint(request.auth.client);
    std::erase_if(permits, [](const auto& permit) { return Clock::now() >= permit.second.expires; });
    if (const auto previous = permits.find(token); previous != permits.end()) {
        if (previous->second.deviceId != deviceId || previous->second.requestDigest != requestDigest)
            fail(L"기존 전송 요청과 일치하지 않습니다.");
        reply_auth(stream, device, request.auth, previous->second.selection_reply());
        finish_authenticated_response(stream);
        return;
    }
    if (permits.size() >= 64) {
        auto oldest = permits.end();
        for (auto it = permits.begin(); it != permits.end(); ++it) {
            const auto& permit = it->second;
            if (!permit.pending && (oldest == permits.end() || permit.expires < oldest->second.expires)) oldest = it;
        }
        if (oldest == permits.end()) fail(L"수신 대기 중인 전송이 너무 많습니다.");
        permits.erase(oldest);
    }
    std::vector<Digest> ids;
    auto batch = std::make_shared<BatchOffer>();
    batch->address = stream.relay_peer().empty() ? address_text(remote) : L"relay";
    batch->sender = sender;
    batch->deviceId = deviceId;
    auto& offers = batch->items;
    offers.reserve(static_cast<size_t>(count));
    ids.reserve(static_cast<size_t>(count));
    for (size_t index = 0; index < count; ++index) {
        const auto id = take_field(entries, Digest{}.size());
        const auto kind = take_field(entries, 1)[0];
        const auto size = decode_number(take_field(entries, Number{}.size()));
        const auto nameSize = decode_number(take_field(entries, Number{}.size()));
        if ((kind != 'F' && kind != 'T') || size > INT64_MAX || !nameSize || nameSize > maximumNameBytes)
            fail(L"전송 요청에 잘못된 항목이 있습니다.");
        auto name = wide(take_field(entries, static_cast<size_t>(nameSize)));
        if (!valid_name(name)) fail(L"받을 수 없는 Windows 이름입니다.");
        offers.push_back({std::move(name), size, kind == 'T'});
        std::copy(id.begin(), id.end(), ids.emplace_back().begin());
    }
    if (!entries.empty()) fail(L"전송 요청 정보가 잘못되었습니다.");
    std::string{}.swap(request.payload);
    const auto senderWatch = stream.watch_approval();
    if (!stream.connected() || WaitForSingleObject(senderWatch.event(), 0) == WAIT_OBJECT_0) return;
    auto selected = callbacks.acceptBatch(batch, stop, senderWatch.event());
    check_stop(stop);
    selected.resize(offers.size(), false);
    size_t selectedCount = 0;
    bool hasData = false;
    for (size_t index = 0; index < selected.size(); ++index) {
        if (!selected[index]) continue;
        hasData |= offers[index].size != 0;
        ++selectedCount;
    }
    const bool insufficient = hasData && !batch_fits(folder, *batch, ids, selected, free_receive_space(folder), stop);
    check_stop(stop);
    if (WaitForSingleObject(senderWatch.event(), 0) == WAIT_OBJECT_0 || !stream.connected()) return;
    const auto approved = insufficient ? 0 : selectedCount;
    const auto lifetime = approved ? 30min : 2min;
    TransferPermit permit{requestDigest, deviceId, sender, Clock::now() + lifetime,
                          std::move(selected), insufficient ? 'Z' : 'Y'};
    if (approved) {
        permit.pending.emplace();
        permit.pending->reserve(approved);
        for (size_t index = 0; index < offers.size(); ++index) {
            if (!permit.selected[index]) continue;
            const auto& offer = offers[index];
            if (offer.directory) {
                if (permit.directories.empty()) permit.directories.resize(offers.size());
                permit.directories[index] = true;
            }
            permit.pending->emplace(index, PlannedItem{ids[index], offer.name, offer.size});
        }
    }
    const auto saved = permits.emplace(token, std::move(permit)).first;
    reply_auth(stream, device, request.auth, saved->second.selection_reply());
    finish_authenticated_response(stream);
    if (insufficient && callbacks.failed) callbacks.failed(L"받은 폴더의 저장 공간이 부족합니다.");
}

void receive_one(Stream& stream, SOCKET listener, Incoming& connections, const fs::path& folder, WaitingConnection& connection,
                 const std::shared_ptr<Control>& control, const Receiver& callbacks, WaitingConnections& waiting,
                 const DeviceKey& device, TransferPermits& permits, RetainedPayloadBuffer& retained,
                 const RelayFileRoute* route = nullptr) {
    const auto& remote = connection.remote;
    const auto version = connection.protocol(stream);
    const auto stop = control->token();
    if (version == planSignature) {
        receive_plan(stream, folder, remote, stop, callbacks, device, permits);
        return;
    }
    bool tree = version == plannedTree;
    if (!tree && version != plannedFile) fail(L"지원하지 않는 전송 형식입니다.");
    PlannedItem* item = nullptr;
    size_t itemIndex{};
    PermitActivity activity;
    {
        const auto request = read_auth(stream, device, Session{}.size() + Number{}.size());
        std::string_view selection(request.payload);
        const std::string token(take_field(selection, Session{}.size()));
        const auto index = decode_number(take_field(selection, Number{}.size()));
        const auto permit = permits.find(token);
        if (permit == permits.end() || permit->second.expires <= Clock::now() ||
            permit->second.deviceId != fingerprint(request.auth.client) || permit->second.selectedStatus != 'Y' ||
            index >= permit->second.selected.size() || !permit->second.selected[static_cast<size_t>(index)]) {
            reply_auth(stream, device, request.auth, "N");
            finish_authenticated_response(stream);
            return;
        }
        activity.permit = &permit->second;
        itemIndex = static_cast<size_t>(index);
        const auto& directories = activity.permit->directories;
        if (tree != (!directories.empty() && directories[itemIndex]))
            fail(L"승인된 전송 유형과 일치하지 않습니다.");
        if (auto& pending = activity.permit->pending; pending) {
            if (const auto entry = pending->find(itemIndex); entry != pending->end()) item = &entry->second;
        }
        if (!item) {
            try {
                reply_auth(stream, device, request.auth, "D");
                finish_authenticated_response(stream);
            } catch (const Error&) {
                // The item is already committed even if this connection closes.
            }
            return;
        }
        reply_auth(stream, device, request.auth, "Y");
    }
    std::unique_ptr<ControlLink> controls;
    {
        Session key{};
        stream.read(key);
        stream.put('T');
        auto channel = accept_control(listener, connections, remote, key, stop, waiting,
                                      device, activity.permit->deviceId, route);
        controls = std::make_unique<ControlLink>(std::move(channel.socket), control, true, callbacks.changed,
                                                 std::move(channel.stream));
    }
    for (;;) {
        Digest id{};
        stream.read(id);
        const auto total = stream.read_number();
        const auto nameSize = stream.read_number();
        if (total > INT64_MAX || nameSize == 0 || nameSize > maximumNameBytes) fail(L"잘못된 파일 정보입니다.");
        std::string encodedName(static_cast<size_t>(nameSize), '\0');
        stream.read(encodedName);
        const auto name = wide(encodedName);
        if (!valid_name(name)) fail(L"받을 수 없는 Windows 이름입니다.");
        const auto address = stream.relay_peer().empty() ? address_text(remote) : L"relay";
        const Offer offer{address, name, total, tree, activity.permit->deviceId,
                          activity.permit->sender, stream.path()};
        if (item->id != id || item->name != name || item->size != total)
            fail(L"승인된 파일 정보와 일치하지 않습니다.");
        const auto available = free_receive_space(folder);
        if (available < total &&
            available < remaining_bytes(folder, total, tree, staging_key(offer.deviceId, id, total, name), stop)) {
            stream.put('Z');
            finish_response(stream);
            if (callbacks.failed) callbacks.failed(L"받은 폴더의 저장 공간이 부족합니다.");
            return;
        }
        stream.put('Y');
        if (callbacks.started) callbacks.started(offer);
        controls->payloadFinished.store(false);
        stream.apply_control(control.get());
        if (callbacks.active) callbacks.active(control, true);
        if (Clock::now() >= retained.deadline) retained = {};
        auto buffer = std::exchange(retained.payload, PayloadBuffer{});
        Meter meter{callbacks.progress, total, name};
        const auto result = tree ? receive_tree(stream, folder, offer, id, stop, meter, buffer)
                                 : receive_file(stream, folder, offer, id, stop, meter, buffer);
        const auto savedAt = Clock::now();
        auto& pending = activity.permit->pending;
        pending->erase(itemIndex);
        if (pending->empty()) pending.reset();
        else if (buffer.storage) retained = {std::move(buffer), savedAt + 5s};
        // A pause during publication must not hold an already committed item's receipt.
        controls->finish_payload(stream);
        bool more{};
        try {
            stream.put('D');
            more = stream.get(8s) == 'N';
            if (!more) finish_response(stream);
        } catch (const Error&) {
            // A retry identifies this committed item through the batch permit.
        }
        meter.update(total, 0, true, savedAt);
        if (callbacks.completed) callbacks.completed(result);
        if (!more) return;
        // The authenticated stream stays bound to the same permit. Never accept
        // an index from another batch, a rejected item, or a committed item.
        if (!pending) fail(L"추가로 승인된 전송 항목이 없습니다.");
        const auto index = stream.read_number();
        if (index >= activity.permit->selected.size()) fail(L"잘못된 전송 항목 번호입니다.");
        itemIndex = static_cast<size_t>(index);
        const auto it = pending->find(itemIndex);
        if (it == pending->end() || !activity.permit->selected[itemIndex])
            fail(L"승인되지 않았거나 이미 저장한 항목입니다.");
        item = &it->second;
        const auto& directories = activity.permit->directories;
        tree = !directories.empty() && directories[itemIndex];
    }
}

} // namespace

void visit_directory(const fs::path& folder,
                     const std::function<void(std::wstring_view, std::uint32_t, std::uint64_t)>& visit) {
    WIN32_FIND_DATAW entry{};
    const auto pattern = folder / L"*";
    const auto opened = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &entry, FindExSearchNameMatch,
                                         nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (opened == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND) return;
        system_error(L"폴더를 읽을 수 없습니다.", error);
    }
    const std::unique_ptr<void, decltype(&FindClose)> search(opened, FindClose);
    do {
        const std::wstring_view name(entry.cFileName);
        if (name == L"." || name == L"..") continue;
        const auto size = (static_cast<std::uint64_t>(entry.nFileSizeHigh) << 32) | entry.nFileSizeLow;
        visit(name, entry.dwFileAttributes, size);
    } while (FindNextFileW(search.get(), &entry));
    const auto error = GetLastError();
    if (error != ERROR_NO_MORE_FILES) system_error(L"폴더를 읽을 수 없습니다.", error);
}

Network::Network() {
    WSADATA data{};
    const int status = WSAStartup(MAKEWORD(2, 2), &data);
    if (status) system_error(L"Windows 네트워크를 초기화할 수 없습니다.", status);
}
Network::~Network() { WSACleanup(); }

fs::path data_folder() {
    PWSTR raw = nullptr;
    const HRESULT status = SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &raw);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(raw, CoTaskMemFree);
    if (FAILED(status)) system_error(L"문서 폴더를 찾을 수 없습니다.", static_cast<DWORD>(status));
    return fs::path(path.get()) / L"FW3 Data" / L"FW3 Transfer";
}
std::string utf8(std::wstring_view value) {
    if (value.empty()) return {};
    const int length = static_cast<int>(value.size());
    const auto needed = static_cast<int>(utf8_size(value));
    std::string result(needed, '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), length, result.data(), needed, nullptr, nullptr);
    return result;
}
std::wstring wide(std::string_view value) {
    if (value.empty()) return {};
    const int length = static_cast<int>(value.size());
    const auto needed = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), length, nullptr, 0);
    if (!needed) return {};
    std::wstring result(needed, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), length, result.data(), needed);
    return result;
}

std::wstring default_pc_name() { return computer_name(); }

void write_durable_setting(const fs::path& path, std::string_view contents, bool replaceWhileRead) {
    write_durable_setting(path, {contents}, replaceWhileRead);
}

void write_durable_setting(const fs::path& path, std::initializer_list<std::string_view> parts, bool replaceWhileRead) {
    std::size_t remaining = MAXDWORD;
    for (const auto part : parts) {
        if (part.size() > remaining) fail(L"저장할 설정이 너무 큽니다.");
        remaining -= part.size();
    }
    std::vector<std::byte> renameBuffer;
    if (replaceWhileRead) {
        const auto destination = fs::absolute(path).native();
        const auto bytes = destination.size() * sizeof(wchar_t);
        renameBuffer.resize(sizeof(FILE_RENAME_INFO) + bytes);
        auto* rename = reinterpret_cast<FILE_RENAME_INFO*>(renameBuffer.data());
        rename->Flags = FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS;
        rename->FileNameLength = static_cast<DWORD>(bytes);
        std::memcpy(rename->FileName, destination.data(), bytes);
    }
    const auto temporary = path.parent_path() / (wide(hex_id(new_session())) + L".tmp");
    const DWORD access = GENERIC_WRITE | (replaceWhileRead ? DELETE : 0);
    const DWORD sharing = replaceWhileRead ? FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE : 0;
    File file(CreateFileW(temporary.c_str(), access, sharing, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (file.value == INVALID_HANDLE_VALUE) system_error(L"임시 설정 파일을 열 수 없습니다.", GetLastError());
    auto failure = ERROR_SUCCESS;
    for (const auto part : parts) {
        if (part.empty()) continue;
        DWORD written{};
        if (!WriteFile(file, part.data(), static_cast<DWORD>(part.size()), &written, nullptr))
            failure = GetLastError();
        else if (written != part.size()) failure = ERROR_WRITE_FAULT;
        if (failure) break;
    }
    if (!failure && !FlushFileBuffers(file)) failure = GetLastError();
    const bool replaced = !failure && replaceWhileRead &&
        SetFileInformationByHandle(file, FileRenameInfoEx, renameBuffer.data(), static_cast<DWORD>(renameBuffer.size()));
    file.close();
    if (!failure && !replaced &&
        !MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        failure = GetLastError();
    if (failure) {
        DeleteFileW(temporary.c_str());
        system_error(L"설정을 안전하게 저장할 수 없습니다.", failure);
    }
}

std::wstring read_pc_name(const fs::path& folder) {
    std::ifstream stream(folder / L"pc-name.txt", std::ios::binary);
    std::array<char, maximumPcName * 4 + 1> buffer{};
    stream.read(buffer.data(), buffer.size());
    const auto encoded = std::string_view(buffer.data(), static_cast<size_t>(stream.gcount()));
    if (encoded.size() == buffer.size()) return {};
    auto name = wide(encoded);
    return valid_pc_name(name) ? name : std::wstring{};
}

void save_pc_name(const fs::path& folder, std::wstring_view name) {
    if (!name.empty() && !valid_pc_name(name))
        fail(L"PC 이름은 공백만 사용하지 않고 48자 이내로 입력하세요.");
    const auto encoded = utf8(name);
    std::error_code error;
    fs::create_directories(folder, error);
    if (error) system_error(L"설정 폴더를 만들 수 없습니다.", error.value());
    const auto final = folder / L"pc-name.txt";
    const auto temporary = folder / (L"pc-name-" + std::to_wstring(GetCurrentProcessId()) + L".tmp");
    std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
    stream.write(encoded.data(), static_cast<std::streamsize>(encoded.size()));
    stream.close();
    if (!stream || !MoveFileExW(temporary.c_str(), final.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        const auto code = stream ? GetLastError() : ERROR_WRITE_FAULT;
        fs::remove(temporary, error);
        system_error(L"PC 이름을 저장할 수 없습니다.", code);
    }
    if (const auto window = FindWindowW(L"FW3TransferWindow", nullptr))
        if (const auto message = RegisterWindowMessageW(pc_name_changed_message))
            PostMessageW(window, message, 0, 0);
}

std::wstring format_progress_bytes(double bytes) {
    constexpr std::wstring_view units[]{L"B", L"KiB", L"MiB", L"GiB", L"TiB", L"PiB"};
    size_t unit = 0;
    while (bytes >= 1024 && unit + 1 < std::size(units)) {
        bytes /= 1024;
        ++unit;
    }
    wchar_t number[32]{};
    swprintf_s(number, unit && bytes < 100 ? L"%.1f" : L"%.0f", bytes);
    return std::wstring(number) + L" " + std::wstring(units[unit]);
}

std::optional<unsigned> parse_rate_limit(std::wstring_view value) noexcept {
    unsigned rate = 0;
    if (value.empty() || value.size() > 7) return {};
    for (const auto digit : value) {
        if (digit < L'0' || digit > L'9') return {};
        rate = rate * 10 + static_cast<unsigned>(digit - L'0');
    }
    if (rate < 64 || rate > 1048576) return {};
    return rate;
}

std::vector<Peer> discover(std::stop_token stop, std::span<const Peer> known, std::vector<WifiDirectOffer>* offers,
                           const fs::path& identityFolder) {
    if (stop.stop_requested()) return {};
    const auto ownId = remote::device_id(identityFolder.empty() ? data_folder() : identityFolder);
    Socket socket(SOCK_DGRAM);
    Incoming replies(socket, FD_READ);
    allow_broadcast(socket);
    const auto networks = subnets();
    broadcast(socket, deviceProbe, networks);
    std::set<ULONG> targets;
    for (const auto& peer : known) {
        if (peer.deviceId == ownId) continue;
        auto target = endpoint(INADDR_ANY);
        if (InetPtonW(AF_INET, peer.address.c_str(), &target.sin_addr) == 1 && other_pc(target, networks))
            targets.insert(target.sin_addr.s_addr);
    }
    for (const auto address : targets) {
        std::set<ULONG> sent;
        for (const auto& network : networks) {
            if (network.interfaceIndex && !((network.address ^ address) & network.mask) &&
                sent.insert(network.interfaceIndex).second)
                send_discovery(socket, deviceProbe, endpoint(address), network);
        }
    }
    std::vector<Peer> peers;
    PresenceSessions sessions;
    const auto deadline = Clock::now() + 650ms;
    while (replies.wait_for_traffic(FD_READ, deadline, stop) == 1) {
        sockaddr_in remote{};
        std::array<char, 512> buffer{};
        const auto count = udp_read(socket, buffer, remote);
        if (count <= 0 || ntohs(remote.sin_port) != port || !other_pc(remote, networks)) continue;
        const std::string_view wire(buffer.data(), count);
        if (offers && is_wifi_direct_offer(wire)) {
            if (auto offer = verified_wifi_direct_offer(wire, ownId)) offers->push_back(std::move(*offer));
            continue;
        }
        auto peer = presence_peer(wire, remote, networks);
        if (peer && peer->deviceId != ownId) sessions.merge(peers, *peer);
    }
    std::erase_if(peers, [](const Peer& peer) { return !peer.online; });
    std::ranges::sort(peers, [](const Peer& a, const Peer& b) {
        return a.name == b.name ? a.address < b.address : a.name < b.name;
    });
    return peers;
}

std::optional<WifiDirectOffer> query_wifi_direct_offer(std::wstring_view address, std::string_view expectedId,
                                                        std::stop_token stop, std::string_view expectedSession) {
    if (stop.stop_requested()) return {};
    auto target = endpoint(INADDR_ANY);
    if (InetPtonW(AF_INET, std::wstring(address).c_str(), &target.sin_addr) != 1 ||
        !other_pc(target, subnets())) return {};
    Socket socket(SOCK_DGRAM);
    Incoming replies(socket, FD_READ);
    std::string memberId;
    struct Candidate {
        std::string session;
        std::optional<bool> android;
        std::optional<WifiDirectOffer> offer;
    };
    std::deque<Candidate> candidates;
    const auto candidateFor = [&](std::string_view session) -> Candidate& {
        const auto found = std::ranges::find(candidates, session, &Candidate::session);
        if (found != candidates.end()) return *found;
        if (candidates.size() == 8) candidates.pop_front();
        return candidates.emplace_back(std::string(session));
    };
    const auto acceptsSession = [&](std::string_view session) {
        return expectedSession.empty() || session == expectedSession;
    };
    udp_write(socket, deviceProbe, target);
    const auto deadline = Clock::now() + 650ms;
    while (replies.wait_for_traffic(FD_READ, deadline, stop) == 1) {
        sockaddr_in sender{};
        std::array<char, 512> buffer{};
        const auto size = udp_read(socket, buffer, sender);
        if (size <= 0 || sender.sin_addr.s_addr != target.sin_addr.s_addr || sender.sin_port != target.sin_port) continue;
        const std::string_view wire(buffer.data(), size);
        Candidate* updated = nullptr;
        if (wire.starts_with(versionReply)) {
            if (const auto parsed = presence_peer(wire, sender);
                parsed && parsed->deviceId == expectedId && acceptsSession(parsed->session)) {
                updated = &candidateFor(parsed->session);
                updated->android = parsed->android;
            }
        } else if (is_wifi_direct_offer(wire)) {
            if (wire.starts_with(wifiDirectMember) && memberId.empty())
                memberId = fingerprint(DeviceKey(data_folder()).public_key());
            if (auto parsed = verified_wifi_direct_offer(wire, memberId);
                parsed && parsed->deviceId == expectedId && acceptsSession(parsed->session)) {
                updated = &candidateFor(parsed->session);
                if (!updated->offer || updated->offer->revision < parsed->revision) updated->offer = std::move(parsed);
            }
        }
        if (updated && updated->android && updated->offer && *updated->android == updated->offer->groupMember)
            return std::move(updated->offer);
    }
    return {};
}

std::wstring scoped_wifi_direct_address(std::wstring_view linkLocal) {
    if (linkLocal.empty()) return {};
    const auto wifi = wifi_direct_interface();
    if (!wifi) return {};
    return std::wstring(linkLocal) + L'%' + std::to_wstring(wifi->scope);
}

namespace {
sockaddr_in ipv4_target(std::wstring_view address) {
    auto target = endpoint(INADDR_ANY);
    if (InetPtonW(AF_INET, std::wstring(address).c_str(), &target.sin_addr) != 1)
        fail(L"올바른 IPv4 주소를 입력하세요.");
    return target;
}

sockaddr_in send_target(std::wstring_view address) {
    const auto target = ipv4_target(address);
    if (!is_nearby(target.sin_addr.s_addr, subnets()))
        throw Error{L"같은 IPv4 서브넷의 PC로만 보낼 수 있습니다.", true};
    return target;
}

#include "image_job.inc"

struct PreparedSource {
    fs::path path;
    std::wstring filename;
    std::string name;
    bool tree{};
    Tree listing;
    std::unique_ptr<File> file;
    std::uint64_t total{};
    Digest id{};
};

PreparedSource prepare_source(const fs::path& source, std::stop_token stop, bool approved) {
    if (source.empty()) fail(L"보낼 파일 또는 폴더의 경로를 입력하세요.");
    std::error_code pathError;
    auto absoluteSource = fs::absolute(source, pathError).lexically_normal();
    if (pathError) system_error(L"보낼 파일 또는 폴더의 경로를 확인할 수 없습니다.", pathError.value());
    if (!absoluteSource.has_filename() && absoluteSource.has_relative_path())
        absoluteSource = absoluteSource.parent_path();
    const auto filename = absoluteSource.filename().native();
    if (!valid_name(filename)) fail(L"보낼 수 없는 Windows 이름입니다.");
    const auto name = utf8(filename);
    if (name.size() > maximumNameBytes) fail(L"이름이 너무 깁니다.");
    const auto sourcePath = extended_path(absoluteSource);
    const auto attributes = GetFileAttributesW(sourcePath.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) system_error(L"보낼 파일 또는 폴더를 열 수 없습니다.", GetLastError());
    const bool tree = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    auto listing = tree ? scan_tree(sourcePath, name, stop, approved) : Tree{};
    auto file = std::make_unique<File>(tree ? INVALID_HANDLE_VALUE
        : CreateFileW(sourcePath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    const auto info = tree ? BY_HANDLE_FILE_INFORMATION{} : source_info(*file, false);
    const auto total = tree ? listing.size : source_size(info);
    const auto id = tree ? listing.id : transfer_id(*file, source, info);
    return {sourcePath, filename, name, tree, std::move(listing), std::move(file), total, id};
}

struct PendingReceipt {
    std::wstring filename;
    std::uint64_t total;
    bool tree;
};

struct Authorization {
    const DeviceKey& key;
    std::string_view expected;
    std::string request;
    Digest id;
    std::optional<PendingReceipt> receipt;
};

void acknowledge_saved_item(Stream& stream) {
    try {
        stream.put('A');
    } catch (const Error&) {
        // The receiver already confirmed that the file was saved.
    }
    stream.finish_writing();
}

struct BatchChannel {
    FileChannel data;
    std::unique_ptr<ControlLink> controls;
    void reset() { controls.reset(); data = {}; }
};

Result send_item(const sockaddr_in& target, const fs::path& source, std::stop_token stop,
                 const Progress& progress, const SendOptions& options, const std::shared_ptr<Control>& control,
                 Authorization& authorization, const RelayFileRoute* route, const SocketBinding* direct,
                 PayloadBuffer& buffer, BatchChannel& batch, size_t index, bool more) {
    const auto prepare = [&] {
        auto item = prepare_source(source, stop, true);
        if (item.id != authorization.id) fail(L"승인 후 원본이 바뀌었습니다. 항목을 다시 보내세요.");
        return item;
    };
    // Once all bytes have been sent, resolve a lost receipt against the same
    // authenticated batch and index before touching the original path again.
    auto& receipt = authorization.receipt;
    auto prepared = receipt ? PreparedSource{} : prepare();
    const auto& [sourcePath, filename, name, tree, listing, file, total, id] = prepared;
    const bool continuing = batch.data.stream != nullptr;
    if (!continuing) batch.data = route ? open_relay_file(*route, stop) :
        protected_local(connect_peer(target, stop, control.get(), direct), stop);
    auto& stream = *batch.data.stream;
    if (!continuing) {
        stream.write((receipt ? receipt->tree : tree) ? plannedTree : plannedFile);
        {
            const auto auth = request_auth(stream, authorization.key, authorization.expected, authorization.request);
            const auto status = read_reply(stream, auth, 1)[0];
            if (status == 'D') {
                acknowledge_saved_item(stream);
                batch.reset();
                const auto saved = receipt ? receipt->total : total;
                if (progress) progress({receipt ? receipt->filename : filename, saved, saved, 0, 0., 0., 0., true});
                return {source, saved, saved};
            }
            if (status != 'Y') {
                stream.put('A');
                stream.finish_writing();
                fail(L"상대 PC에서 이전 수신 승인을 찾을 수 없습니다.");
            }
            if (receipt) {
                prepared = prepare();
                receipt.reset();
            }
        }
        {
            const auto key = new_session();
            stream.write(key);
            if (stream.get(8s) != 'T') fail(L"상대 PC가 전송 제어를 지원하지 않습니다.");
            auto channel = route ? open_relay_file(*route, stop) :
                protected_local(connect_peer(target, stop, nullptr, direct), stop);
            channel.stream->write(controlSignature);
            const auto auth = request_auth(*channel.stream, authorization.key, authorization.expected,
                                           {key.data(), key.size()});
            if (read_reply(*channel.stream, auth, 1) != "Y") fail(L"상대 기기에서 전송 제어를 승인하지 않았습니다.");
            batch.controls = std::make_unique<ControlLink>(std::move(channel.socket), control, false, options.changed,
                                                     std::move(channel.stream));
        }
    }
    auto& controls = batch.controls;
    controls->payloadFinished.store(false);
    const auto position = encode_number(index);
    stream.write_fields({continuing ? Data(position) : Data{}, id, encode_number(total), encode_number(name.size()), name});
    const char approval = stream.get(approvalTime + 5s);
    if (approval != 'Y') {
        stream.finish_writing();
        if (approval == 'Z') fail(L"받는 PC의 저장 공간이 부족합니다.");
        fail(L"상대 PC가 수신을 거절했습니다.");
    }
    if (options.connected) options.connected(direct ? ConnectionPath::wifiDirect : stream.path());
    stream.apply_control(control.get());
    Meter meter{progress, total, filename};
    meter.update(0);
    std::uint64_t resumed = 0;
    if (tree) {
        stream.write_fields({encode_number(listing.manifest.size()), listing.manifest});
        if (stream.get(resumeTime) != 'M') fail(L"상대 PC가 폴더 목록을 받지 못했습니다.");
        require_directory(sourcePath);
        std::uint64_t done = 0;
        for (const auto& item : listing.items) {
            check_stop(stop);
            if (item.directory) continue;
            verify_parents(sourcePath, item.path);
            const auto path = sourcePath / item.path;
            const File entry(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                         FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
            if (file_identity(source_info(entry, true)) != item.identity)
                fail(L"전송 중 원본 폴더의 파일이 바뀌었습니다. 폴더를 다시 보내세요.");
            meter.file = item.path.native();
            resumed += send_payload(stream, entry, item.size, buffer.for_payload(item.size), *control, meter, done,
                                    options.bytesPerSecond);
            done += item.size;
        }
    } else {
        resumed = send_payload(stream, *file, total, buffer.for_payload(total), *control, meter, 0, options.bytesPerSecond);
    }
    // The peer's storage confirmation remains independent of the payload pause.
    controls->finish_payload(stream);
    // Android publishes a received folder through its document provider after writing the staging files.
    const auto commitTime = tree ? resumeTime + std::chrono::seconds(total / (4 * 1024 * 1024)) :
                                   30s;
    char response;
    try {
        response = stream.get(commitTime);
    } catch (const Error&) {
        receipt.emplace(std::move(prepared.filename), total, tree);
        throw;
    }
    if (response != 'D') fail(L"상대 PC가 전송 항목의 저장을 완료하지 못했습니다.");
    if (more) {
        try { stream.put('N'); } catch (const Error&) { batch.reset(); }
    } else acknowledge_saved_item(stream);
    meter.update(total, 0, true);
    return {source, total, resumed};
}

void append_number(std::string& output, std::uint64_t value) {
    const auto number = encode_number(value);
    output.append(number.begin(), number.end());
}

void wait_retry(std::stop_token stop, unsigned attempt) {
    std::mutex mutex;
    std::condition_variable_any changed;
    std::unique_lock lock(mutex);
    changed.wait_for(lock, stop, 1s * attempt, [] { return false; });
    check_stop(stop);
}
} // namespace

Result send(std::wstring_view address, const fs::path& source, std::stop_token outer,
            const Progress& progress, const SendOptions& options) {
    Result result;
    send_batch(address, {source}, outer, progress, options, {}, [&](size_t, const Result& item) { result = item; });
    return result;
}

void send_batch(std::wstring_view address, const std::vector<fs::path>& paths, std::stop_token outer,
                const Progress& progress, const SendOptions& options, const BatchStarted& started,
                const BatchResult& completed) {
    if (paths.empty()) fail(L"보낼 파일 또는 폴더의 경로를 입력하세요.");
    bool useRelay = address == L"relay";
    if (useRelay && !remote::valid_device_id(options.expectedDevice))
        fail(L"중계 전송에 상대 기기의 인증 키가 필요합니다.");
    sockaddr_in target{};
    std::optional<SocketBinding> direct;
    std::wstring_view lanFallback = options.lanFallbackAddress;
    if ((lanFallback == address && !options.directEndpoint) || options.expectedDevice.empty()) lanFallback = {};
    const auto switchToLan = [&] {
        if (lanFallback.empty()) return false;
        const auto fallback = std::exchange(lanFallback, {});
        try { target = send_target(fallback); }
        catch (const Error&) { return false; }
        direct.reset();
        return true;
    };
    const auto control = options.control ? options.control : std::make_shared<Control>();
    std::stop_callback cancel(outer, [&] { control->cancel(); });
    const auto stop = control->token();
    const auto identityFolder = options.identityFolder.empty() ? data_folder() : options.identityFolder;
    const auto settings = useRelay ? tunnel::read_settings(identityFolder) :
        options.relayFallback ? relay_settings_for_host(identityFolder) : std::nullopt;
    if (useRelay && !settings) fail(L"외부 연결을 사용하려면 중계 서버를 먼저 설정하세요.");
    if (!useRelay) {
        try {
            if (!options.directEndpoint) target = send_target(address);
            else {
                target = ipv4_target(address);
                direct = wifi_direct_binding(*options.directEndpoint, target);
            }
        }
        catch (const Error& error) {
            if (!error.unavailable) throw;
            if (!switchToLan()) {
                if (!settings || !remote::valid_device_id(options.expectedDevice)) throw;
                useRelay = true;
            }
        }
    }
    const auto peer = !useRelay && options.expectedDevice.empty() ? query_peer(target, stop) : std::optional<Peer>{};
    if (options.expectedDevice.empty() && !peer)
        fail(L"상대 기기를 찾을 수 없습니다. 양쪽에서 최신 FW3 Transfer를 실행하세요.");
    const auto& expected = options.expectedDevice.empty() ? peer->deviceId : options.expectedDevice;
    if (options.peerIdentified) options.peerIdentified(expected);
    const DeviceKey key(identityFolder);
    const auto local = settings ? fingerprint(key.public_key()) : std::string{};
    const auto route = settings ? std::optional<RelayFileRoute>{{*settings, key, local, expected}} : std::nullopt;
    const auto session = new_session();
    const std::string token(session.begin(), session.end());
    std::string payload = token;
    auto sender = options.senderName.empty() ? read_pc_name(identityFolder) : options.senderName;
    if (sender.empty()) sender = default_pc_name();
    if (!valid_pc_name(sender)) fail(L"보내는 PC 이름이 올바르지 않습니다.");
    const auto senderName = utf8(sender);
    append_number(payload, senderName.size());
    payload += senderName;
    std::vector<Digest> itemIds;
    itemIds.reserve(paths.size());
    append_number(payload, paths.size());
    for (size_t index = 0; index < paths.size(); ++index) {
        try {
            const auto prepared = prepare_source(paths[index], stop, false);
            if (planItemHeaderSize + prepared.name.size() > maximumManifestBytes - payload.size())
                fail(L"전송 항목 목록을 처리할 수 있는 크기를 초과했습니다.");
            itemIds.push_back(prepared.id);
            payload.append(prepared.id.begin(), prepared.id.end());
            payload.push_back(prepared.tree ? 'T' : 'F');
            append_number(payload, prepared.total);
            append_number(payload, prepared.name.size());
            payload += prepared.name;
        } catch (Error& error) {
            error.item = index;
            throw;
        }
    }
    const auto approvePlan = [&] {
        auto link = useRelay ? open_relay_file(*route, stop) :
            protected_local(connect_peer(target, stop, nullptr, direct ? &*direct : nullptr), stop);
        auto& stream = *link.stream;
        stream.write(planSignature);
        const auto auth = request_auth(stream, key, expected, payload);
        auto decision = read_reply(stream, auth, paths.size());
        stream.put('A');
        stream.finish_writing();
        return decision;
    };
    const auto reconnect = [&](const auto& operation) {
        unsigned retries = 0;
        for (;;) {
            try {
                return operation();
            } catch (const Error& error) {
                if (stop.stop_requested() || (!error.interrupted && !error.unavailable) ||
                    retries >= options.reconnectAttempts) throw;
                if (options.retrying) options.retrying(++retries);
                else ++retries;
                if (!useRelay && switchToLan()) continue;
                // A dropped stream does not imply that the peer moved. Retry the
                // authenticated endpoint once before waiting or probing the LAN.
                if (retries == 1 && error.interrupted && !useRelay && !direct) continue;
                wait_retry(stop, retries);
                if (!useRelay && !query_peer(target, stop)) {
                    const auto nearby = discover(stop, {}, nullptr, identityFolder);
                    const auto relocated = std::ranges::find(nearby, expected, &Peer::deviceId);
                    if (relocated != nearby.end()) {
                        target = send_target(relocated->address);
                        direct.reset();
                    } else if (route) {
                        useRelay = true;
                        direct.reset();
                    }
                }
            }
        }
    };
    const auto selected = reconnect(approvePlan);
    if (selected.find('Z') != selected.npos) fail(L"받는 PC의 저장 공간이 부족합니다.");
    if (selected.find('Y') == selected.npos) fail(L"상대 PC가 수신을 거절했습니다.");
    PayloadBuffer buffer;
    BatchChannel batch;
    const auto last = selected.rfind('Y');
    for (size_t index = 0; index < paths.size(); ++index) {
        if (selected[index] != 'Y') continue;
        if (started) started(index);
        Authorization authorization{key, expected, token, itemIds[index]};
        append_number(authorization.request, index);
        Result result;
        try {
            result = reconnect([&] {
                try {
                    return send_item(target, paths[index], stop, progress, options, control, authorization,
                                     useRelay ? &*route : nullptr, direct ? &*direct : nullptr, buffer,
                                     batch, index, index != last);
                } catch (...) {
                    batch.reset();
                    throw;
                }
            });
        } catch (Error& error) {
            error.item = index;
            throw;
        }
        if (completed) completed(index, result);
    }
}

void allow_image_job(const fs::path& identity, std::string_view peer, bool allow) {
    auto path = image_job::permission(identity, peer);
    if (!allow) { fs::remove(path); return; }
    fs::create_directories(identity);
    const DeviceKey device(identity);
    const auto proof = device.sign(digest_of({image_job::prefix, peer}));
    write_durable_setting(path, std::string_view(proof.data(), proof.size()), true);
}

size_t run_image_job(std::wstring_view address, std::string_view peer, const fs::path& identity,
                     const fs::path& archive, const fs::path& destination, std::wstring_view format, std::stop_token stop) {
    return image_job::run(send_target(address), peer, identity, archive, destination, format, stop);
}

void receive(const fs::path& destination, std::stop_token stop, const Receiver& callbacks) {
    std::error_code error;
    const auto folder = fs::absolute(destination, error);
    if (error) system_error(L"받은 파일 폴더를 열 수 없습니다.", error.value());
    fs::create_directories(extended_path(folder), error);
    if (error) system_error(L"받은 파일 폴더를 만들 수 없습니다.", error.value());
    Socket listener(SOCK_STREAM);
    bind_port(listener);
    configure_transfer(listener);
    if (listen(listener, 4) != 0) system_error(L"수신을 시작할 수 없습니다.", WSAGetLastError());
    Incoming connections(listener, FD_ACCEPT);
    std::unique_ptr<AdvertisedName> fallback;
    if (!callbacks.name) fallback = std::make_unique<AdvertisedName>(read_pc_name(data_folder()));
    auto& advertised = callbacks.name ? *callbacks.name : *fallback;
    const auto identityFolder = callbacks.identityFolder.empty() ? data_folder() : callbacks.identityFolder;
    const DeviceKey device(identityFolder);
    const auto deviceId = fingerprint(device.public_key());
    ReceiveSubnets localNetworks;
    if (callbacks.listening) callbacks.listening();
    std::jthread announcer([&](std::stop_token token) {
        try {
            Presence::listen(token, advertised, deviceId, callbacks,
                [&](std::string_view body) { return signed_wifi_direct_offer(device, body); },
                [&](std::string_view wire) {
                    if (!callbacks.wifiDirectChanged) return;
                    try {
                        if (auto offer = verified_wifi_direct_offer(wire, deviceId))
                            callbacks.wifiDirectChanged(*offer);
                    } catch (const Error&) {}
                });
        } catch (const Error& problem) {
            if (callbacks.discoveryFailed) callbacks.discoveryFailed(problem.message);
            else if (callbacks.failed) callbacks.failed(problem.message);
        }
    });
    std::stop_callback stopDiscovery(stop, [&] { announcer.request_stop(); });
    WaitingConnections waiting;
    TransferPermits permits;
    RetainedPayloadBuffer receiveBuffer;
    image_job::Server images;
    std::mutex receiveMutex;
    SocketEvent receiverChanged;
    std::jthread relayHost([&](std::stop_token token) {
        tunnel::listen(identityFolder, deviceId, relay::Service::files, token,
            [&](tunnel::Connection& route, const tunnel::Settings& settings) {
                std::unique_lock lock(receiveMutex, std::try_to_lock);
                if (!lock) return;
                struct WakeAfterReceive {
                    std::unique_lock<std::mutex>& lock;
                    WSAEVENT event;
                    ~WakeAfterReceive() {
                        lock.unlock();
                        WSASetEvent(event);
                    }
                } wake{lock, receiverChanged.value};
                WaitingConnection item{std::make_unique<Socket>(route.socket), {}, {}};
                route.release();
                try {
                    const auto control = std::make_shared<Control>();
                    std::stop_callback cancel(token, [&] { control->cancel(); });
                    Stream stream(*item.socket, control->token());
                    stream.protect(true, route.peer, route.direct);
                    const RelayFileRoute peer{settings, device, deviceId, route.peer};
                    receive_one(stream, listener, connections, folder, item, control, callbacks, waiting, device, permits,
                                receiveBuffer, &peer);
                } catch (const Error& problem) {
                    if (!token.stop_requested() && callbacks.failed) callbacks.failed(problem.message);
                }
            });
    });
    std::stop_callback stopRelay(stop, [&] { relayHost.request_stop(); });
    while (!stop.stop_requested()) {
        WSAResetEvent(receiverChanged.value);
        auto timeout = WSA_INFINITE;
        {
            std::unique_lock lock(receiveMutex, std::try_to_lock);
            if (lock) timeout = expire_permits(permits, receiveBuffer, Clock::now());
        }
        auto connection = waiting.take();
        if (!connection.socket) {
            if (connections.next_event(stop, receiverChanged.value, timeout) != 1) continue;
            connection = take_connection(listener);
        }
        if (!connection.socket) continue;
        const auto& networks = localNetworks.get();
        const auto remoteAddress = connection.remote.sin_addr.s_addr;
        if (!is_nearby(remoteAddress, networks)) continue;
        try {
            std::unique_lock lock(receiveMutex, std::try_to_lock);
            if (!lock) continue;
            const auto socket = connection.socket->value;
            nonblocking(socket);
            const BOOL noDelay = TRUE;
            setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));
            const auto control = std::make_shared<Control>();
            std::stop_callback cancel(stop, [&] { control->cancel(); });
            if (!connection.secured)
                connection.secured = std::make_unique<Stream>(socket, control->token(), local_connection_path(socket, remoteAddress, networks));
            auto& stream = *connection.secured;
            stream.use_stop(control->token());
            if (images.dispatch(connection, identityFolder, device)) continue;
            receive_one(stream, listener, connections, folder, connection, control, callbacks, waiting, device, permits,
                        receiveBuffer);
        } catch (const Error& problem) {
            if (!stop.stop_requested() && callbacks.failed) callbacks.failed(problem.message);
        }
    }
}

namespace folder_sync::detail {

namespace {
constexpr std::string_view protocol = "FW3 folder sync 5";

Wire make_wire(Stream& stream) {
    return {
        [&stream](std::span<const char> data) { stream.write(data); },
        [&stream](std::span<char> data) { stream.read(data, 10min); }
    };
}
}

bool connect(const fs::path& data, std::wstring_view address, std::string_view peer, std::stop_token stop,
             const Session& session) {
    auto target = send_target(address);
    target.sin_port = htons(folder_sync::port);
    const auto socket = connect_peer(target, stop, nullptr);
    const DeviceKey device(data);
    Stream stream(*socket, stop);
    stream.use_socket_events();
    stream.protect(false, {}, false);
    const auto auth = request_auth(stream, device, peer, protocol);
    const auto response = read_reply(stream, auth, 1)[0];
    if (response == 'B') return false;
    if (response != 'Y') fail(L"상대 PC의 폴더 동기화 설정과 Transfer 버전을 확인하세요.");
    auto wire = make_wire(stream);
    session(wire, stop);
    return true;
}

void listen(const fs::path& data, std::string_view peer, std::stop_token stop, const Admit& admit,
            const std::function<void()>& listening) {
    const DeviceKey device(data);
    Socket listener(SOCK_STREAM);
    bind_port(listener, folder_sync::port);
    if (::listen(listener, 4) != 0)
        system_error(L"폴더 동기화 수신을 시작할 수 없습니다.", WSAGetLastError());
    Incoming incoming(listener, FD_ACCEPT);
    if (!stop.stop_requested() && listening) listening();
    while (incoming.next(stop)) {
        auto connection = take_connection(listener);
        if (!connection.socket || !is_nearby(connection.remote.sin_addr.s_addr, subnets())) continue;
        try {
            Stream stream(*connection.socket, stop);
            stream.use_socket_events();
            stream.protect(true, {}, false);
            const auto request = read_auth(stream, device, protocol.size());
            bool accepted = false;
            const bool allowed = request.payload == protocol && fingerprint(request.auth.client) == peer;
            if (allowed) {
                auto wire = make_wire(stream);
                admit(wire, [&](std::stop_token sessionStop) {
                    stream.use_stop(sessionStop);
                    reply_auth(stream, device, request.auth, "Y");
                    accepted = true;
                });
            }
            if (!accepted) reply_auth(stream, device, request.auth, allowed ? "B" : "N");
        } catch (const Error&) {}
    }
}

fs::path relative(std::string_view path) { return tree_relative(path); }

void validate_component(std::wstring_view name) {
    if (!valid_name(name)) fail(L"잘못된 폴더 전송 경로입니다.");
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name.data(), static_cast<int>(name.size()),
                             nullptr, 0, nullptr, nullptr))
        fail(L"유니코드 텍스트를 변환할 수 없습니다.");
}

std::string nonce() { return hex_id(new_session()); }

std::string digest_hex(const Digest& digest) { return hex_id(digest); }

std::string manifest_key(std::string_view first, std::string_view second) {
    return digest_hex(digest_of({first, second}));
}
}

std::array<char, 32> file_sha256(const fs::path& path, std::uint64_t size, std::stop_token stop) {
    const File file(CreateFileW(extended_path(path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (file.value == INVALID_HANDLE_VALUE) system_error(L"검증할 파일을 열 수 없습니다.", GetLastError());
    return file_sha256_handle(file, size, stop);
}
std::array<char, 32> file_sha256_handle(void* handle, std::uint64_t size, std::stop_token stop) {
    FILE_ATTRIBUTE_TAG_INFO attributes{};
    if (!GetFileInformationByHandleEx(handle, FileAttributeTagInfo, &attributes, sizeof(attributes)) ||
        attributes.FileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT) ||
        file_size(handle) != size)
        fail(L"검증할 파일의 형식이나 크기가 바뀌었습니다.");
    std::array<char, 128 * 1024> buffer;
    return prefix_hash(handle, size, buffer, stop);
}
namespace {
constexpr unsigned short invitationPort = 47642;

std::optional<RelayInvitation> parse_invitation(std::string_view payload) {
    if (payload.starts_with("K\n")) {
        RelayInvitation invitation;
        invitation.deployment=true;
        invitation.name=wide(payload.substr(2));
        if (!valid_pc_name(invitation.name)) return {};
        return invitation;
    }
    const auto first = payload.find('\n');
    const auto second = first == payload.npos ? first : payload.find('\n', first + 1);
    const auto third = second == payload.npos ? second : payload.find('\n', second + 1);
    if (first != 1 || second == payload.npos || third == payload.npos ||
        (payload.front() != 'H' && payload.front() != 'P' && payload.front() != 'A')) return {};
    RelayInvitation invitation;
    invitation.hosted = payload.front() == 'H';
    invitation.android = payload.front() == 'A';
    invitation.server = wide(payload.substr(first + 1, second - first - 1));
    const auto portText = payload.substr(second + 1, third - second - 1);
    if (portText.empty() || portText.size() > 5 || portText.find_first_not_of("0123456789") != portText.npos)
        return {};
    for (char digit : portText) invitation.port = invitation.port * 10 + static_cast<unsigned>(digit - '0');
    invitation.name = wide(payload.substr(third + 1));
    if (!tunnel::valid_endpoint(invitation.server, invitation.port) || !valid_pc_name(invitation.name)) return {};
    return invitation;
}
} // namespace

bool invite_relay_peer(const fs::path& identity, const RelayInvitation& offer, std::stop_token stop,
                       const std::function<std::string()>& issueKey) {
    if (!remote::valid_device_id(offer.peer) || (!offer.deployment && !tunnel::valid_endpoint(offer.server, offer.port)) ||
        !valid_pc_name(offer.name)) return false;
    auto target = send_target(offer.address);
    target.sin_port = htons(invitationPort);
    const auto socket = connect_peer(target, stop, nullptr);
    const DeviceKey key(identity);
    Stream stream(*socket, stop);
    stream.protect(false, {}, false);
    const auto payload = offer.deployment ? "K\n"+utf8(offer.name) :
                         std::string(offer.hosted ? "H\n" : "P\n") + utf8(offer.server) + '\n' +
                         std::to_string(offer.port) + '\n' + utf8(offer.name);
    const auto auth = request_auth(stream, key, offer.peer, payload);
    if (read_reply(stream, auth, 1) != "Y") return false;
    auto credential = (offer.hosted || offer.deployment) ? issueKey() : std::string{};
    struct Clear { std::string& s; ~Clear(){SecureZeroMemory(s.data(),s.size());} } clear{credential};
    relay::Key decoded{};
    if (offer.deployment ? credential.size()!=32 : offer.hosted && !relay::decode_key(credential, decoded)) return false;
    stream.write_number(credential.size());
    stream.write(credential);
    return read_reply(stream, auth, 1) == "D";
}

void listen_relay_invitations(const fs::path& identity, std::stop_token stop,
                              const RelayInvitationApproval& approve, const RelayInvitationApply& apply) {
    const DeviceKey key(identity);
    Socket listener(SOCK_STREAM);
    bind_port(listener, invitationPort);
    if (listen(listener, 4) != 0)
        system_error(L"외부망 등록 요청을 받을 수 없습니다.", WSAGetLastError());
    Incoming connections(listener, FD_ACCEPT);
    while (connections.next(stop)) {
        auto connection = take_connection(listener);
        if (!connection.socket || !is_nearby(connection.remote.sin_addr.s_addr, subnets())) continue;
        try {
            nonblocking(connection.socket->value);
            Stream stream(*connection.socket, stop);
            stream.protect(true, {}, false);
            const auto request = read_auth(stream, key, 512);
            auto invitation = parse_invitation(request.payload);
            if (!invitation) continue;
            invitation->peer = fingerprint(request.auth.client);
            if (request.auth.client == key.public_key()) continue;
            invitation->address = address_text(connection.remote);
            if (!approve(*invitation, stop, [&] { return stream.connected(); })) {
                reply_auth(stream, key, request.auth, "N");
                continue;
            }
            reply_auth(stream, key, request.auth, "Y");
            const auto size = stream.read_number();
            if (size != (invitation->deployment ? 32 : invitation->hosted ? 64 : 0)) continue;
            std::string credential(static_cast<size_t>(size), '\0');
            struct Clear { std::string& s; ~Clear(){SecureZeroMemory(s.data(),s.size());} } clear{credential};
            if (size) stream.read(credential, 8s);
            relay::Key decoded{};
            const bool applied = (invitation->deployment || !size || relay::decode_key(credential, decoded)) &&
                                 apply(*invitation, credential, stop);
            reply_auth(stream, key, request.auth, applied ? "D" : "N");
        } catch (const Error&) {
            if (stop.stop_requested()) break;
        } catch (const std::exception&) {}
    }
}

namespace remote {
namespace {

constexpr auto remoteHandshakeTimeout = 8s;
constexpr std::string_view controlProtocol = "FW3 Remote Y";
static_assert(controlProtocol.size() == screenProtocols.front().size());
static_assert(mobileScreenProtocol.size() == screenProtocols.front().size());
static_assert(gameScreenProtocol.size() == screenProtocols.front().size());
static_assert(guestDisplayProtocol.size() == screenProtocols.front().size());

std::array<char, 6> mode_bytes(Mode mode) {
    const auto scale = mode.displayScale | (mode.singleDisplay ? 0x8000u : 0u);
    const auto width = mode.width | (mode.framesPerSecond == 30 ? halfRateWidthFlag : 0);
    return {static_cast<char>(width & 0xff), static_cast<char>(width >> 8),
            static_cast<char>(mode.height & 0xff), static_cast<char>(mode.height >> 8),
            static_cast<char>(scale & 0xff), static_cast<char>(scale >> 8)};
}

Mode read_mode(const std::array<char, 6>& bytes) {
    const auto width = decode_number({bytes.data(), 2});
    Mode result{static_cast<std::uint16_t>(width & ~halfRateWidthFlag),
                static_cast<std::uint16_t>(decode_number({bytes.data() + 2, 2}))};
    result.framesPerSecond = (width & halfRateWidthFlag) ? 30 : 60;
    return result;
}

Digest remote_proof(std::string_view version, std::string_view role, const TlsStream& tls,
                    const Authentication& auth, Data mode, Data offered, Data accepted) {
    return digest_of({version, role, tls.binding(), auth.client, auth.server, auth.clientNonce,
                      auth.serverNonce, mode, offered, accepted});
}

unsigned char authenticate_viewer(TlsStream& tls, const DeviceKey& key, std::string_view expectedId, Mode mode) {
    Authentication auth;
    auth.client = key.public_key();
    auth.clientNonce = new_session();
    const auto fields = mode_bytes(mode);
    const auto dimensions = std::span(fields).first(mode.displayScale ? 6 : 4);
    const bool screen = mode.view != View::game && mode.view != View::control;
    const std::array<char, 1> supported{
        static_cast<char>(screenCapabilities | (mode.remoteLogin ? sourceFpsCapability : 0))};
    std::array<char, 1> selected{};
    const auto offered = std::span(supported).first(screen ? 1 : 0);
    const auto accepted = std::span(selected).first(offered.size());
    const auto version = mode.view == View::game ? gameScreenProtocol :
        mode.view == View::control ? controlProtocol : mode.displayScale ? mobileScreenProtocol :
        mode.view == View::guestDisplay ? guestDisplayProtocol : screenProtocols[mode.view == View::current ? 1 : 0];
    tls.write(version);
    tls.write(auth.client);
    tls.write(auth.clientNonce);
    tls.write(dimensions, offered);
    tls.read(auth.server);
    tls.read(auth.serverNonce);
    tls.read(accepted);
    if (static_cast<unsigned char>(selected[0]) & ~static_cast<unsigned char>(supported[0]))
        fail(L"지원하지 않는 원격 화면 기능을 받았습니다.");
    Proof proof{};
    tls.read(proof);
    const auto id = fingerprint(auth.server);
    if (id != expectedId || !DeviceKey::verify(auth.server,
        remote_proof(version, "host", tls, auth, dimensions, offered, accepted), proof))
        fail(L"등록한 원격 PC의 인증 키가 일치하지 않습니다.");
    tls.write(key.sign(remote_proof(version, "viewer", tls, auth, dimensions, offered, accepted)));
    return mode.view == View::game ? appInputCapabilities : static_cast<unsigned char>(selected[0]);
}

struct RemotePeer {
    std::string id;
    Mode mode;
    unsigned char capabilities;
};

RemotePeer authenticate_host(TlsStream& tls, const DeviceKey& key) {
    std::array<char, screenProtocols.front().size()> versionBytes{};
    tls.read(versionBytes);
    const std::string_view version(versionBytes.data(), versionBytes.size());
    const auto selected = std::ranges::find(screenProtocols, version);
    const bool guestDisplay = version == guestDisplayProtocol;
    const bool control = version == controlProtocol;
    const bool mobileDisplay = version == mobileScreenProtocol;
    const bool game = version == gameScreenProtocol;
    if (!control && !mobileDisplay && !game && !guestDisplay && selected == screenProtocols.end())
        fail(L"지원하지 않는 원격 접속 버전입니다.");
    Authentication auth;
    tls.read(auth.client);
    tls.read(auth.clientNonce);
    std::array<char, 6> fields{};
    const auto dimensions = std::span(fields).first(mobileDisplay ? 6 : 4);
    tls.read(dimensions);
    std::array<char, 1> supported{};
    const auto offered = std::span(supported).first(!control && !game ? 1 : 0);
    tls.read(offered);
    if (static_cast<unsigned char>(supported[0]) & ~screenCapabilities)
        fail(L"지원하지 않는 원격 화면 기능을 요청했습니다.");
    const auto accepted = offered;
    auto mode = read_mode(fields);
    if (mobileDisplay) {
        const auto scale = decode_number({fields.data() + 4, 2});
        mode.displayScale = static_cast<std::uint16_t>(scale & 0x7fff);
        mode.singleDisplay = (scale & 0x8000) != 0;
        if (!mode.displayScale) fail(L"화면 배율을 지정하세요.");
    }
    if (game) {
        mode.view = View::game;
        if (!valid_game_resolution(mode.width, mode.height))
            fail(L"지원하지 않는 게임 화면 해상도입니다.");
    } else if (guestDisplay) {
        mode.view = View::guestDisplay;
    } else if (control) mode.view = View::control;
    else if (version == screenProtocols.back()) mode.view = View::current;
    if (!mode.valid()) fail(L"지원하지 않는 원격 화면 해상도입니다.");
    auth.server = key.public_key();
    auth.serverNonce = new_session();
    tls.write(auth.server);
    tls.write(auth.serverNonce, accepted);
    tls.write(key.sign(remote_proof(version, "host", tls, auth, dimensions, offered, accepted)));
    Proof proof{};
    tls.read(proof);
    if (!DeviceKey::verify(auth.client, remote_proof(version, "viewer", tls, auth, dimensions, offered, accepted), proof))
        fail(L"원격 접속을 요청한 PC를 인증할 수 없습니다.");
    return {fingerprint(auth.client), mode, game ? appInputCapabilities : static_cast<unsigned char>(supported[0])};
}

std::size_t payload_limit(Message type, bool fromHost) {
    switch (type) {
    case Message::audioSamples: if (fromHost) return audioPacketBytes; break;
    case Message::status: if (fromHost) return 1024; break;
    case Message::managedRoute: if (fromHost) return 0; break;
    case Message::sourceFps:
    case Message::videoRate: return 1;
    case Message::audioControl: if (!fromHost) return 1; break;
    case Message::audioStatus:
    case Message::cursorShape: if (fromHost) return 1; break;
    case Message::pointer:
    case Message::relativePointer:
    case Message::appMenuSelect: if (!fromHost) return 4; break;
    case Message::appMenuPress: if (!fromHost) return 0; break;
    case Message::appMenu: if (fromHost) return appMenuLimit; break;
    case Message::appInputMode: return 1;
    case Message::mediaKey: if (!fromHost) return 1; break;
    case Message::button: if (!fromHost) return 2; break;
    case Message::wheel:
    case Message::key: if (!fromHost) return 3; break;
    case Message::ready: if (fromHost) return 6; break;
    case Message::denied: if (fromHost) return 0; break;
    case Message::release: if (!fromHost) return 0; break;
    case Message::keepAlive: return 0;
    case Message::clipboard: return clipboardPacket;
    case Message::inputStatus: if (fromHost) return 1; break;
    case Message::gameCatalog: if (fromHost) return gameCatalogLimit; break;
    case Message::gameSelect: if (!fromHost) return gameIdLimit; break;
    case Message::gamepad: if (!fromHost) return gamepadReportBytes; break;
    case Message::gamepadStatus: if (fromHost) return 1; break;
    case Message::gameClockProbe: if (!fromHost) return 0; break;
    case Message::gameClockReply: if (fromHost) return 16; break;
    case Message::timedFrame: if (fromHost) return maximumFrame + sizeof(TimedFrameHeader); break;
    default: break;
    }
    fail(L"지원하지 않는 원격 접속 메시지입니다.");
}

bool game_message(Message type) noexcept {
    return type == Message::gameCatalog || type == Message::gameSelect ||
           type == Message::gamepad || type == Message::gamepadStatus || type == Message::relativePointer ||
           type == Message::appMenuPress || type == Message::appMenu || type == Message::appMenuSelect ||
           type == Message::appInputMode;
}

bool game_clock_message(Message type) noexcept {
    return type == Message::gameClockProbe || type == Message::gameClockReply;
}

struct MessageDeadline {
    std::optional<Clock::time_point>& deadline;
    MessageDeadline(std::optional<Clock::time_point>& value, Clock::duration timeout) : deadline(value) {
        deadline = Clock::now() + timeout;
    }
    ~MessageDeadline() { deadline.reset(); }
};

} // namespace

struct Channel::State {
    std::unique_ptr<Socket> socket;
    std::stop_source cancel;
    std::stop_callback<std::function<void()>> owner;
    Stream stream;
    std::optional<Clock::time_point> handshakeEnd{Clock::now() + remoteHandshakeTimeout};
    std::optional<Clock::time_point> receiveEnd, sendEnd;
    bool server;
    bool startingGame{};
    std::optional<Message> greeting;
    std::vector<char> greetingData;
    unsigned char capabilities{};
    View view{View::control};
    ConnectionPath path{ConnectionPath::lan};
    TlsStream tls;
    std::unique_ptr<VideoLane> video;

    State(std::unique_ptr<Socket> connection, std::stop_token stop, bool inbound)
        : socket(std::move(connection)), owner(stop, [this] { disconnect(); }), stream(*socket, cancel.get_token()),
          server(inbound),
          tls([this](Bytes target) { return stream.read_some(target, read_timeout()); },
              [this](Data bytes) { stream.write(bytes, handshakeEnd ? handshakeEnd : sendEnd); }, inbound) {}

    Clock::duration read_timeout() const {
        if (handshakeEnd) return time_left(*handshakeEnd);
        return receiveEnd ? time_left(*receiveEnd) : stalled;
    }
    void disconnect() noexcept {
        cancel.request_stop();
        shutdown(*socket, SD_BOTH);
    }
};

bool Mode::valid() const noexcept {
    if (framesPerSecond != 30 && framesPerSecond != 60) return false;
    if (remoteLogin && (view != View::current || displayScale || singleDisplay)) return false;
    if (displayScale) {
        if (view != View::extended || displayScale < 100 || displayScale > 300 ||
            displayScale % 25) return false;
        const auto shorter = std::min(width, height), longer = std::max(width, height);
        return (shorter == 1248 && longer == 1972) || (shorter == 936 && longer == 1478) ||
               (shorter == 1848 && longer == 2448) || (shorter == 1386 && longer == 1836);
    }
    if (singleDisplay) return false;
    if (view == View::control) return width == 0 && height == 0;
    return width >= 320 && height >= 200 && !(width % 2) && !(height % 2) && width <= 3840 && height <= 2160;
}

bool valid_device_id(std::string_view id) {
    return id.size() == deviceIdSize && id.find_first_not_of("0123456789abcdef") == id.npos;
}

bool wired_routing_enabled(const fs::path& identityFolder) {
    return std::ifstream(identityFolder / L"wired-remote.txt").get() == '1';
}

void save_wired_routing(const fs::path& identityFolder, bool enabled) {
    write_durable_setting(identityFolder / L"wired-remote.txt", enabled ? "1\n" : "0\n", true);
}

std::string device_id(const fs::path& identityFolder) {
    return fingerprint(DeviceKey(identityFolder).public_key());
}

Channel::Channel(std::unique_ptr<State> state) : state_(std::move(state)) {}
Channel::~Channel() = default;
void Channel::stop() noexcept { state_->disconnect(); }
std::stop_token Channel::stop_token() const noexcept { return state_->cancel.get_token(); }
ConnectionPath Channel::connection_path() const noexcept { return state_->path; }
int Channel::round_trip_millis() const noexcept {
    ULONG version{};
    TCP_INFO_v0 stats{};
    DWORD bytes{};
    if (WSAIoctl(*state_->socket, SIO_TCP_INFO, &version, sizeof(version), &stats, sizeof(stats),
                 &bytes, nullptr, nullptr) != 0 || bytes < sizeof(stats) || !stats.RttUs) return -1;
    return static_cast<int>(stats.RttUs / 1000);
}
bool Channel::can_switch_source_fps() const noexcept { return state_->capabilities & sourceFpsCapability; }
bool Channel::can_receive_cursor() const noexcept { return state_->capabilities & cursorCapability; }
bool Channel::can_stream_audio() const noexcept { return state_->view == View::game || (state_->capabilities & audioCapability); }
bool Channel::shares_clipboard() const noexcept { return state_->capabilities & clipboardCapability; }
bool Channel::reports_input_status() const noexcept { return state_->capabilities & inputStatusCapability; }
bool Channel::has_video() const noexcept { return state_->view != View::control; }

bool Channel::allows(Message type) const noexcept {
    switch (type) {
    case Message::clipboard: return shares_clipboard();
    case Message::inputStatus: return reports_input_status();
    case Message::cursorShape: return can_receive_cursor();
    case Message::videoRate: return has_video();
    case Message::sourceFps: return has_video() && can_switch_source_fps();
    case Message::audioControl:
    case Message::audioStatus:
    case Message::audioSamples: return can_stream_audio();
    default: return state_->view == View::game || (!game_message(type) && !game_clock_message(type));
    }
}

void Channel::send(Message type, std::span<const char> payload) {
    if (!allows(type) || payload.size() > payload_limit(type, state_->server))
        fail(L"이 연결에서 지원하지 않는 원격 접속 메시지입니다.");
    if (type == Message::keepAlive) send_video_checkpoint();
    const MessageDeadline deadline(state_->sendEnd, stalled);
    const auto size = encode_number(payload.size());
    const std::array<char, 5> header{static_cast<char>(type), size[0], size[1], size[2], size[3]};
    state_->tls.write(header, payload);
}

void Channel::send_inputs(std::span<const Outgoing> messages) {
    InputPacket packet;
    for (const auto& message : messages) {
        if (!is_consent_input(message.type) || !allows(message.type) ||
            message.size != payload_limit(message.type, state_->server) || !packet.append(message))
            fail(L"원격 입력 형식이 올바르지 않습니다.");
    }
    const MessageDeadline deadline(state_->sendEnd, stalled);
    state_->tls.write(std::span(packet.bytes).first(packet.used));
}

void Channel::send_timed_frame(std::span<const char> payload, const FrameMeasurements& measurements,
                               Clock::time_point sendStart) {
    if (!state_->server || !has_video() || payload.empty() || payload.size() > maximumFrame)
        fail(L"원격 영상 측정 데이터를 보낼 수 없습니다.");
    const TimedFrameHeader timing{measurements, monotonic_microseconds(sendStart)};
    if (state_->video) {
        state_->video->send(payload, timing);
        return;
    }
    const MessageDeadline deadline(state_->sendEnd, 5s);
    const auto size = encode_number(payload.size() + sizeof(TimedFrameHeader));
    std::array<char, 5 + sizeof(TimedFrameHeader)> header{static_cast<char>(Message::timedFrame),
        size[0], size[1], size[2], size[3]};
    std::memcpy(header.data() + 5, &timing, sizeof(timing));
    state_->tls.write(header, payload);
}

void Channel::send_video_checkpoint() {
    if (state_->server && state_->video) state_->video->checkpoint();
}

void Channel::configure_video_transport() {
    if (!(state_->capabilities & videoDatagramCapability)) return;
    namespace wire = video_datagram;
    const MessageDeadline receiveDeadline(state_->receiveEnd, 3s);
    const MessageDeadline sendDeadline(state_->sendEnd, 3s);
    wire::Key key{};
    wire::Offer offer{};
    char ready{};
    if (state_->server) {
        if (state_->path != ConnectionPath::relay && state_->path != ConnectionPath::externalDirect &&
            BCryptGenRandom(nullptr, key.data(), static_cast<ULONG>(key.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0)
            state_->video = VideoLane::bind_to(*state_->socket, key, true);
        const auto datagramPort = state_->video ? state_->video->port() : 0;
        offer = wire::make_offer(static_cast<std::uint16_t>(datagramPort), key);
        state_->tls.write(offer);
        SecureZeroMemory(offer.data(), offer.size());
        SecureZeroMemory(key.data(), key.size());
        state_->tls.read({&ready, 1});
        if (ready != 1 || !state_->video || !state_->video->accept()) state_->video.reset();
        ready = static_cast<char>(state_->video != nullptr);
        state_->tls.write({&ready, 1});
        state_->tls.read({&ready, 1});
        if (ready != 1) state_->video.reset();
    } else {
        state_->tls.read(offer);
        const auto datagramPort = wire::read_le<std::uint16_t>(offer.data());
        if (datagramPort) {
            std::memcpy(key.data(), offer.data() + sizeof(datagramPort), key.size());
            state_->video = VideoLane::bind_to(*state_->socket, key, false);
            if (state_->video && !state_->video->announce(*state_->socket, datagramPort)) state_->video.reset();
        }
        SecureZeroMemory(offer.data(), offer.size());
        SecureZeroMemory(key.data(), key.size());
        ready = static_cast<char>(state_->video != nullptr);
        state_->tls.write({&ready, 1});
        state_->tls.read({&ready, 1});
        if (ready != 1 || !state_->video || !state_->video->confirm()) state_->video.reset();
        ready = static_cast<char>(state_->video != nullptr);
        state_->tls.write({&ready, 1});
    }
}

bool Channel::uses_video_datagrams() const noexcept { return state_->video != nullptr; }
bool Channel::video_needs_key_frame() { return state_->video && state_->video->needs_key_frame(); }
void* Channel::video_feedback_event() const noexcept { return state_->video ? state_->video->feedback_event() : nullptr; }
void Channel::receive_video_datagrams(std::stop_token stop, IncomingFrames& incoming) {
    if (!state_->video) return;
    state_->video->receive(stop, [&](std::vector<char>&& frame) {
        const auto now = Clock::now();
        return incoming.push({Message::timedFrame, now, std::move(frame), now}, stop);
    }, [&](std::size_t length) { return incoming.video_buffer(length); });
}

Message Channel::receive(std::vector<char>& payload, std::chrono::microseconds* bodyRead, const ReceiveBuffer& buffer) {
    if (state_->greeting) {
        const auto type = *std::exchange(state_->greeting, std::nullopt);
        (buffer ? buffer(type, state_->greetingData.size()) : payload).swap(state_->greetingData);
        if (bodyRead) *bodyRead = {};
        return type;
    }
    const MessageDeadline deadline(state_->receiveEnd, state_->startingGame ? 40s : stalled);
    std::array<char, 5> header{};
    state_->tls.read(header);
    const auto length = decode_number({header.data() + 1, 4});
    const auto type = static_cast<Message>(static_cast<unsigned char>(header[0]));
    if (type == Message::timedFrame && (!has_video() || length <= sizeof(TimedFrameHeader)))
        fail(L"원격 영상 측정 데이터가 올바르지 않습니다.");
    if (!allows(type) || length > payload_limit(type, !state_->server))
        fail(L"이 연결에서 지원하지 않는 원격 접속 메시지입니다.");
    const auto begin = bodyRead ? Clock::now() : Clock::time_point{};
    auto& destination = buffer ? buffer(type, static_cast<std::size_t>(length)) : payload;
    destination.resize(static_cast<std::size_t>(length));
    if (length) state_->tls.read(destination);
    if (bodyRead) *bodyRead = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - begin);
    return type;
}

Mode Channel::receive_ready(Mode requested) {
    std::vector<char> payload;
    struct ResetGameStart {
        bool& flag;
        ~ResetGameStart() { flag = false; }
    } clear{state_->startingGame};
    state_->startingGame = requested.view == View::game;
    const auto message = receive(payload);
    if (message == Message::denied)
        fail(requested.remoteLogin ? L"Linux 서버가 이 기기를 허용하지 않았습니다. 기기 메뉴에서 SSH로 다시 인증하세요."
                                   : L"상대 PC에서 이 기기의 원격 제어를 허용하세요.");
    if (message == Message::status) throw Error{wide({payload.data(), payload.size()})};
    if (message != Message::ready) fail(L"원격 화면을 시작할 수 없습니다.");
    if (!has_video()) {
        if (!payload.empty()) fail(L"원격 컨트롤러의 준비 응답이 올바르지 않습니다.");
        return requested;
    }
    if (payload.size() != (requested.displayScale ? 6u : 4u)) fail(L"상대 PC가 원격 영상 해상도를 보내지 않았습니다.");
    const auto dimension = [&](unsigned offset) {
        return static_cast<std::uint16_t>(static_cast<unsigned char>(payload[offset]) |
            (static_cast<unsigned>(static_cast<unsigned char>(payload[offset + 1])) << 8));
    };
    auto encoded = requested;
    encoded.width = dimension(0);
    encoded.height = dimension(2);
    if (requested.displayScale) encoded.displayScale = dimension(4);
    if (!encoded.valid() || encoded.width > requested.width || encoded.height > requested.height)
        fail(L"상대 PC가 올바르지 않은 원격 영상 해상도를 보냈습니다.");
    configure_video_transport();
    return encoded;
}

std::unique_ptr<Channel> connect(std::wstring_view address, std::string_view expectedId,
                                 const fs::path& identityFolder, Mode mode, std::stop_token stop, bool localApps,
                                 const std::optional<WifiDirectEndpoint>& directEndpoint) {
    if (!mode.valid()) fail(L"지원하지 않는 모니터 해상도입니다.");
    if (!valid_device_id(expectedId)) fail(L"접속할 PC의 인증 키가 필요합니다.");
    const bool game = mode.view == View::game;
    const bool wired = mode.view != View::control && wired_routing_enabled(identityFolder);
    if (wired && (address == L"relay" || directEndpoint || address.find(L'%') != address.npos))
        fail(L"유선망 라우팅이 켜져 있습니다. 상대 기기의 로컬 유선 IPv4 주소로 연결하세요.");
    if (mode.remoteLogin && (address == L"relay" || directEndpoint || address.find(L'%') != address.npos))
        fail(L"원격 로그인은 일반 IPv4 연결을 사용합니다.");
    const DeviceKey key(identityFolder);
    auto targetPort = mode.remoteLogin ? loginPort : game ? (localApps ? localAppPort : gamePort) : port;
    const auto zone = address.find(L'%');
    if (game && address == L"relay") fail(L"게임 호스트의 로컬 IPv4 주소를 입력하세요.");
    auto settings = address == L"relay" ? tunnel::read_settings(identityFolder) : std::nullopt;
    if (address == L"relay" && !settings) fail(L"외부 연결을 사용하려면 중계 서버를 먼저 설정하세요.");
    auto path = ConnectionPath::lan;
    const auto openSocket = [&]() -> std::unique_ptr<Socket> {
        if (wired) {
            auto target = ipv4_target(address);
            target.sin_port = htons(targetPort);
            if (!is_loopback(target.sin_addr.s_addr)) {
                const auto binding = ethernet_binding(target);
                path = ConnectionPath::ethernet;
                return connect_peer(target, stop, nullptr, &binding);
            }
        }
        if (directEndpoint) {
            auto target = endpoint(INADDR_ANY, targetPort);
            if (InetPtonW(AF_INET, std::wstring(address).c_str(), &target.sin_addr) != 1)
                throw Error{L"Wi-Fi Direct 연결 주소를 확인할 수 없습니다.", true};
            const auto binding = wifi_direct_binding(*directEndpoint, target);
            path = ConnectionPath::wifiDirect;
            return connect_peer(target, stop, nullptr, &binding);
        }
        if (zone != address.npos) {
            const std::wstring literal(address.substr(0, zone));
            const auto wifi = wifi_direct_interface();
            sockaddr_in6 target{};
            if (!wifi || address.substr(zone + 1) != std::to_wstring(wifi->scope) ||
                InetPtonW(AF_INET6, literal.c_str(), &target.sin6_addr) != 1 ||
                !IN6_IS_ADDR_LINKLOCAL(&target.sin6_addr))
                throw Error{L"Wi-Fi Direct 연결을 확인할 수 없습니다.", true};
            target.sin6_family = AF_INET6;
            target.sin6_port = htons(targetPort);
            target.sin6_scope_id = wifi->scope;
            path = ConnectionPath::wifiDirect;
            return connect_peer(target, stop, nullptr);
        }
        if (!settings) {
            try {
                auto target = send_target(address);
                target.sin_port = htons(targetPort);
                auto socket = connect_peer(target, stop, nullptr);
                path = local_connection_path(*socket, target.sin_addr.s_addr, subnets());
                return socket;
            } catch (const Error& error) {
                if (game || targetPort == managedPort || !error.unavailable || stop.stop_requested()) throw;
                settings = relay_settings_for_host(identityFolder);
                if (!settings) throw;
            }
        }
        const auto local = fingerprint(key.public_key());
        const auto deadline = Clock::now() + 1800ms;
        for (;;) {
            auto route = tunnel::open(*settings, local, relay::Role::dial, relay::Service::remote, expectedId, stop);
            if (route.status == relay::Reply::paired) {
                path = route.direct ? ConnectionPath::externalDirect : ConnectionPath::relay;
                auto socket = std::make_unique<Socket>(route.socket);
                route.release();
                return socket;
            }
            if ((route.status != relay::Reply::unavailable && route.status != relay::Reply::expired) ||
                Clock::now() >= deadline || stop.stop_requested())
                throw Error{L"상대 기기가 중계 서버에 접속해 있지 않습니다.", true};
            std::mutex mutex;
            std::condition_variable_any retry;
            std::unique_lock lock(mutex);
            retry.wait_until(lock, stop, std::min(deadline, Clock::now() + 180ms), [] { return false; });
        }
    };
    const auto authenticate = [&] {
        auto state = std::make_unique<Channel::State>(openSocket(), stop, false);
        state->capabilities = authenticate_viewer(state->tls, key, expectedId, mode);
        state->handshakeEnd.reset();
        state->view = mode.view;
        state->path = path;
        return std::unique_ptr<Channel>(new Channel(std::move(state)));
    };
    auto channel = authenticate();
    if (targetPort == port && !settings && mode.view != View::control) {
        auto& state = *channel->state_;
        const auto greeting = channel->receive(state.greetingData);
        if (greeting == Message::managedRoute) {
            channel.reset();
            targetPort = managedPort;
            return authenticate();
        }
        state.greeting = greeting;
    }
    return channel;
}

void listen(const fs::path& identityFolder, std::stop_token stop, const HostCallbacks& callbacks) {
    if (!callbacks.allowed || !callbacks.session) return;
    const DeviceKey key(identityFolder);
    Socket listener(SOCK_STREAM, AF_INET6);
    const DWORD v6Only = 0;
    if (setsockopt(listener, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&v6Only), sizeof(v6Only)) != 0)
        system_error(L"원격 접속 수신 포트를 설정할 수 없습니다.", WSAGetLastError());
    const BOOL enabled = TRUE;
    if (setsockopt(listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&enabled),
                   sizeof(enabled)) != 0)
        system_error(L"원격 접속 수신 포트를 설정할 수 없습니다.", WSAGetLastError());
    sockaddr_in6 local{};
    local.sin6_family = AF_INET6;
    const auto listenPort = callbacks.gamesOnly ? (callbacks.localApps ? localAppPort : gamePort) :
                            callbacks.managedOnly ? managedPort : port;
    local.sin6_port = htons(listenPort);
    if (bind(listener, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) != 0 || ::listen(listener, 4) != 0)
        system_error((L"수신 포트 " + std::to_wstring(listenPort) + L"을 열 수 없습니다.").c_str(), WSAGetLastError());
    Incoming connections(listener, FD_ACCEPT);
    std::mutex activeSession;
    const auto serve = [&](std::unique_ptr<Socket> socket, std::stop_token sessionStop,
                           ConnectionPath path, std::string_view relayPeer, bool loopback = false) {
        bool authorized = false;
        try {
            nonblocking(*socket);
            setsockopt(*socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&enabled), sizeof(enabled));
            auto state = std::make_unique<Channel::State>(std::move(socket), sessionStop, true);
            const auto [id, mode, capabilities] = authenticate_host(state->tls, key);
            state->capabilities = capabilities;
            state->view = mode.view;
            state->handshakeEnd.reset();
            state->path = path;
            Channel channel(std::move(state));
            std::unique_lock lock(activeSession, std::try_to_lock);
            if (callbacks.gamesOnly != (mode.view == View::game) ||
                (!relayPeer.empty() && id != relayPeer) || !lock || !callbacks.allowed(id)) {
                channel.send(Message::denied);
                return;
            }
            if (mode.view != View::control && !loopback && wired_routing_enabled(identityFolder)) {
                if (path != ConnectionPath::lan || !use_accepted_ethernet(*channel.state_->socket)) {
                    constexpr std::string_view message = "상대 PC의 유선망 라우팅이 켜져 있습니다. 상대 PC의 유선 IPv4 주소로 연결하세요.";
                    channel.send(Message::status, message);
                    return;
                }
                channel.state_->path = ConnectionPath::ethernet;
            }
            // Both listeners share a single display, input and audio session.
            struct SessionLock {
                HANDLE handle{};
                ~SessionLock() { if (handle) ReleaseMutex(handle); }
            } shared;
            if (callbacks.sessionMutex) {
                const auto result = WaitForSingleObject(callbacks.sessionMutex, 0);
                if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED) {
                    channel.send(Message::denied);
                    return;
                }
                shared.handle = callbacks.sessionMutex;
            }
            authorized = true;
            callbacks.session(channel, mode, id);
        } catch (const Error& error) {
            if (authorized && !sessionStop.stop_requested() && callbacks.failed) callbacks.failed(error.message);
        } catch (const std::exception& error) {
            if (authorized && !sessionStop.stop_requested() && callbacks.failed) callbacks.failed(wide(error.what()));
        }
    };
    std::jthread relayHost([&](std::stop_token token) {
        if (callbacks.gamesOnly || callbacks.managedOnly) return;
        const auto id = fingerprint(key.public_key());
        tunnel::listen(identityFolder, id, relay::Service::remote, token,
            [&](tunnel::Connection& route, const tunnel::Settings&) {
                auto socket = std::make_unique<Socket>(route.socket);
                route.release();
                serve(std::move(socket), token, route.direct ? ConnectionPath::externalDirect : ConnectionPath::relay, route.peer);
            });
    });
    std::stop_callback stopRelay(stop, [&] { relayHost.request_stop(); });
    if (callbacks.ready) callbacks.ready();
    while (!stop.stop_requested()) {
        sockaddr_in6 peer{};
        int addressSize = sizeof(peer);
        Socket accepted(accept(listener, reinterpret_cast<sockaddr*>(&peer), &addressSize));
        if (accepted.value == INVALID_SOCKET) {
            if (WSAGetLastError() != WSAEWOULDBLOCK) system_error(L"원격 접속 수신에 실패했습니다.", WSAGetLastError());
            if (!connections.next(stop)) break;
            continue;
        }
        auto path = ConnectionPath::lan;
        bool loopback = false;
        if (IN6_IS_ADDR_V4MAPPED(&peer.sin6_addr)) {
            ULONG address{};
            std::memcpy(&address, peer.sin6_addr.u.Byte + 12, sizeof(address));
            loopback = is_loopback(address);
            const auto networks = subnets();
            if (!is_nearby(address, networks)) continue;
            sockaddr_in6 localSocket{};
            int localLength = sizeof(localSocket);
            if (getsockname(accepted, reinterpret_cast<sockaddr*>(&localSocket), &localLength) == 0 &&
                IN6_IS_ADDR_V4MAPPED(&localSocket.sin6_addr)) {
                ULONG localAddress{};
                std::memcpy(&localAddress, localSocket.sin6_addr.u.Byte + 12, sizeof(localAddress));
                if (std::ranges::any_of(networks, [&](const Subnet& network) {
                        return direct_subnet(network, localAddress, address);
                    })) path = ConnectionPath::wifiDirect;
            }
        } else {
            if (!IN6_IS_ADDR_LINKLOCAL(&peer.sin6_addr)) continue;
            const auto wifi = wifi_direct_interface();
            if (!wifi || wifi->scope != peer.sin6_scope_id) continue;
            path = ConnectionPath::wifiDirect;
        }
        serve(std::make_unique<Socket>(std::move(accepted)), stop, path, {}, loopback);
    }
}

} // namespace remote
} // namespace fw3::transfer
