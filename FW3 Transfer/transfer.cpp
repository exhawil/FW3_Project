#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <bcrypt.h>
#include <dpapi.h>
#include <mstcpip.h>
#include <shlobj.h>

#include "transfer.hpp"
#include "remote_channel.hpp"
#include "remote_gamepad.hpp"
#include "remote_clipboard.hpp"
#include "remote_tls.hpp"
#include "relay_client.hpp"

#include <algorithm>
#include <array>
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
#include <set>
#include <thread>
#include <unordered_map>

namespace fw3::transfer {
namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using Bytes = std::span<char>;
using Data = std::span<const char>;
constexpr std::string_view probe = "FW3Transfer/1?";
constexpr std::string_view reply = "FW3Transfer/1!";
constexpr std::string_view presenceProbe = "FW3Transfer/2?";
constexpr std::string_view presenceHello = "FW3Transfer/2+";
constexpr std::string_view presenceReply = "FW3Transfer/2=";
constexpr std::string_view presenceBye = "FW3Transfer/2-";
constexpr std::string_view deviceProbe = "FW3Transfer/3?";
constexpr std::string_view wifiDirectOffer = "FW3Transfer/3W";
constexpr std::string_view extendedBatchProbe = "FW3Transfer/3*";
constexpr std::string_view deviceHello = "FW3Transfer/3+";
constexpr std::string_view deviceReply = "FW3Transfer/3=";
constexpr std::string_view deviceBye = "FW3Transfer/3-";
constexpr std::string_view controlledFile = "FW3FILE2";
constexpr std::string_view controlledTree = "FW3TREE2";
constexpr std::string_view plannedFile = "FW3FILE3";
constexpr std::string_view plannedTree = "FW3TREE3";
constexpr std::string_view planSignature = "FW3PLAN1";
constexpr std::string_view controlSignature = "FW3CTRL1";
using Session = std::array<char, 16>;
constexpr std::string_view signature = "FW3FILE1";
constexpr std::string_view treeSignature = "FW3TREE1";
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
    explicit Socket(int type) : value(socket(AF_INET, type, 0)) {
        if (value == INVALID_SOCKET) system_error(L"소켓을 열 수 없습니다.", WSAGetLastError());
    }
    explicit Socket(SOCKET accepted) : value(accepted) {}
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
void configure_transfer(SOCKET socket) {
    const int buffer = 2 * 1024 * 1024;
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

bool ready(SOCKET socket, bool writing, Clock::time_point deadline, std::stop_token stop) {
    while (!stop.stop_requested()) {
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
        if (remaining <= 0ms) break;
        timeval timeout{0, static_cast<long>(std::min(remaining, 200ms).count() * 1000)};
        fd_set sockets{}, errors{};
        FD_SET(socket, &sockets);
        if (writing) FD_SET(socket, &errors);
        const int count = select(0, writing ? nullptr : &sockets, writing ? &sockets : nullptr,
                                 writing ? &errors : nullptr, &timeout);
        if (count > 0) return true;
        if (count == SOCKET_ERROR) system_error(L"네트워크 대기에 실패했습니다.", WSAGetLastError());
    }
    return false;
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
    bool next(std::stop_token stop) { return next_event(stop) != 0; }
    int next_event(std::stop_token stop, WSAEVENT wake = WSA_INVALID_EVENT) {
        std::stop_callback cancel(stop, [this] { WSASetEvent(cancelled_.value); });
        const WSAEVENT events[]{cancelled_.value, incoming_.value, wake};
        const auto result = WSAWaitForMultipleEvents(wake ? 3 : 2, events, FALSE, WSA_INFINITE, FALSE);
        if (result == WSA_WAIT_EVENT_0 || stop.stop_requested()) return 0;
        if (result == WSA_WAIT_EVENT_0 + 2) return 2;
        WSANETWORKEVENTS network{};
        if (result == WSA_WAIT_FAILED || WSAEnumNetworkEvents(socket_, incoming_.value, &network) == SOCKET_ERROR)
            system_error(L"네트워크 수신 대기에 실패했습니다.", WSAGetLastError());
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

class Stream {
public:
    Stream(SOCKET socket, std::stop_token stop) : socket_(socket), stop_(stop) {}
    void protect(bool inbound, std::string_view expected, bool direct) {
        relayPeer_ = expected;
        path_ = direct ? ConnectionPath::direct : ConnectionPath::relay;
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
    bool buffered() const noexcept { return tls_ && tls_->buffered(); }
    std::string_view relay_peer() const noexcept { return relayPeer_; }
    ConnectionPath path() const noexcept { return path_; }
    Data binding() const noexcept { return tls_ ? Data(tls_->binding()) : Data{}; }
    void apply_control(Control* control) { control_ = control; }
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
    void write(Data bytes, std::optional<Clock::time_point> deadline = std::nullopt) {
        if (!tls_) { write_socket(bytes, deadline); return; }
        tlsDeadline_ = deadline;
        try { tls_->write(bytes); }
        catch (const std::exception& error) { throw Error{wide(error.what()), false, true}; }
    }
    size_t read_some(Bytes bytes, Clock::duration timeout = stalled) {
        if (!tls_) return read_socket(bytes, timeout);
        if (control_) control_->wait();
        check_stop(stop_);
        tlsDeadline_.reset();
        tlsTimeout_ = timeout;
        try { return tls_->read_some(bytes); }
        catch (const std::exception& error) { throw Error{wide(error.what()), false, true}; }
    }
private:
    void write_socket(Data bytes, std::optional<Clock::time_point> deadline) {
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
                wait(true, deadline ? time_left(*deadline) : stalled);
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
            wait(false, timeout);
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
    void wait_for_peer_close() const {
        if (ready(socket_, false, Clock::now() + 1s, stop_)) {
            char trailing{};
            recv(socket_, &trailing, 1, 0);
        }
    }
    void put(char value) { write({&value, 1}); }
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
        if (!control_) {
            if (ready(socket_, writing, Clock::now() + timeout, stop_)) return;
            check_stop(stop_);
            throw StreamTimeout{};
        }
        auto deadline = Clock::now() + timeout;
        do {
            if (control_ && control_->wait()) deadline = Clock::now() + timeout;
            if (ready(socket_, writing, std::min(deadline, Clock::now() + 200ms), stop_)) return;
            check_stop(stop_);
        } while (Clock::now() < deadline || (control_ && control_->paused()));
        check_stop(stop_);
        throw StreamTimeout{};
    }
    SOCKET socket_;
    std::stop_token stop_;
    Control* control_{};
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

struct Subnet { ULONG address, mask; };
std::vector<Subnet> subnets() {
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
    if (status != NO_ERROR) return result;
    for (auto* adapter = adapters; adapter; adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp || adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* item = adapter->FirstUnicastAddress; item; item = item->Next) {
            if (item->OnLinkPrefixLength == 0 || item->OnLinkPrefixLength > 32) continue;
            const auto* address = reinterpret_cast<const sockaddr_in*>(item->Address.lpSockaddr);
            result.push_back({address->sin_addr.s_addr, htonl(0xffffffffUL << (32 - item->OnLinkPrefixLength))});
        }
    }
    return result;
}

bool is_loopback(ULONG address) { return (ntohl(address) >> 24) == 127; }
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
void broadcast(SOCKET socket, std::string_view message, const std::vector<Subnet>& networks) {
    for (const auto& network : networks)
        if (network.mask != INADDR_BROADCAST)
            udp_write(socket, message, endpoint(network.address | ~network.mask));
    udp_write(socket, message, endpoint(INADDR_BROADCAST));
}
bool other_pc(const sockaddr_in& remote, const std::vector<Subnet>& networks) {
    const auto address = remote.sin_addr.s_addr;
    return !is_loopback(address) && is_nearby(address, networks) &&
           std::ranges::none_of(networks, [address](const Subnet& subnet) { return subnet.address == address; });
}
std::optional<Peer> presence_peer(std::string_view wire, const sockaddr_in& remote) {
    if (wire.starts_with(reply)) {
        const auto name = wide(wire.substr(reply.size()));
        if (!valid_pc_name(name)) return {};
        return Peer{name, address_text(remote), {}, true};
    }
    const bool identified = wire.starts_with(deviceHello) || wire.starts_with(deviceReply) || wire.starts_with(deviceBye);
    const bool leaving = wire.starts_with(presenceBye) || wire.starts_with(deviceBye);
    if (!identified && !leaving && !wire.starts_with(presenceHello) && !wire.starts_with(presenceReply)) return {};
    if (wire.size() < presenceHello.size() + Session{}.size()) return {};
    wire.remove_prefix(presenceHello.size());
    const std::string session(wire.substr(0, Session{}.size()));
    wire.remove_prefix(Session{}.size());
    std::string deviceId;
    if (identified) {
        if (wire.size() < deviceIdSize) return {};
        deviceId = wire.substr(0, deviceIdSize);
        if (deviceId.find_first_not_of("0123456789abcdef") != deviceId.npos) return {};
        wire.remove_prefix(deviceIdSize);
    }
    // Android's optional suffix keeps the friendly name compatible with older peers.
    constexpr std::string_view androidSuffix = "\xe2\x81\xa3";
    const bool mobile = identified && !leaving && (wire == "FW3 Android" || wire.ends_with(androidSuffix));
    if (mobile && wire.ends_with(androidSuffix)) wire.remove_suffix(androidSuffix.size());
    auto name = wide(wire);
    if (leaving ? !wire.empty() : !valid_pc_name(name)) return {};
    return Peer{std::move(name), address_text(remote), session, !leaving, std::move(deviceId), mobile};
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
void AdvertisedName::set(std::wstring name) {
    std::lock_guard lock(state_->mutex);
    if (state_->value == name) return;
    state_->value = std::move(name);
    WSASetEvent(state_->changed.value);
}

struct AddressChange {
    HANDLE handle{};
    explicit AddressChange(WSAEVENT event) {
        NotifyUnicastIpAddressChange(AF_INET, changed, event, FALSE, &handle);
    }
    ~AddressChange() { if (handle) CancelMibChangeNotify2(handle); }
    static void CALLBACK changed(void* context, MIB_UNICASTIPADDRESS_ROW*, MIB_NOTIFICATION_TYPE) {
        WSASetEvent(static_cast<WSAEVENT>(context));
    }
};

struct Presence {
    static void run(SOCKET socket, std::stop_token stop, AdvertisedName& identity,
                    const std::function<void(const Peer&)>& changed, std::string_view deviceId,
                    const std::function<void()>& started,
                    const std::function<std::string(std::string_view)>& signOffer,
                    const std::function<void(std::string_view)>& readOffer) {
        Incoming incoming(socket, FD_READ);
        const auto id = new_session();
        const std::string session(id.begin(), id.end());
        const auto legacy = std::string(reply) + utf8(computer_name());
        auto& name = *identity.state_;
        const AddressChange addressChange(name.changed.value);
        std::string directOffer;
        std::uint64_t offerRevision{};
        const auto snapshot = [&] {
            std::lock_guard lock(name.mutex);
            WSAResetEvent(name.changed.value);
            if (signOffer && name.wifiDirectRevision != offerRevision) {
                directOffer = signOffer(session + std::to_string(name.wifiDirectRevision) + '\t' +
                    utf8(name.wifiDirectName) + '\t' + utf8(name.wifiDirectSsid));
                offerRevision = name.wifiDirectRevision;
            }
            return utf8(name.value.empty() ? computer_name() : name.value);
        };
        std::string display = snapshot();
        auto networks = subnets();
        auto refreshed = Clock::now();
        const auto announce = [&] {
            broadcast(socket, std::string(presenceHello) + session + display, networks);
            if (!deviceId.empty()) broadcast(socket, std::string(deviceHello) + session + std::string(deviceId) + display, networks);
            if (!directOffer.empty()) broadcast(socket, directOffer, networks);
        };
        announce();
        // One startup query also finds running versions that predate presence announcements.
        if (changed) {
            broadcast(socket, probe, networks);
            broadcast(socket, deviceProbe, networks);
        }
        if (started) started();
        while (const auto event = incoming.next_event(stop, name.changed.value)) {
            if (event == 2) {
                display = snapshot();
                networks = subnets();
                refreshed = Clock::now();
                announce();
                continue;
            }
            std::array<char, 512> buffer{};
            sockaddr_in remote{};
            const int count = udp_read(socket, buffer, remote);
            if (count <= 0) continue;
            const std::string_view message(buffer.data(), count);
            if (Clock::now() - refreshed >= 5s) {
                networks = subnets();
                refreshed = Clock::now();
            }
            if (!is_nearby(remote.sin_addr.s_addr, networks)) continue;
            if (message == probe) {
                udp_write(socket, legacy, remote);
                continue;
            }
            if (message == presenceProbe) {
                udp_write(socket, std::string(presenceReply) + session + display, remote);
                continue;
            }
            if ((message == deviceProbe || message == extendedBatchProbe) && !deviceId.empty()) {
                udp_write(socket, std::string(deviceReply) + session + std::string(deviceId) + display, remote);
                if (!directOffer.empty()) udp_write(socket, directOffer, remote);
                continue;
            }
            if (message.starts_with(wifiDirectOffer)) {
                if (readOffer && other_pc(remote, networks) && ntohs(remote.sin_port) == port) readOffer(message);
                continue;
            }
            if (!other_pc(remote, networks) || ntohs(remote.sin_port) != port) continue;
            const auto peer = presence_peer(message, remote);
            if (!peer || peer->session == session) continue;
            if (message.starts_with(presenceHello))
                udp_write(socket, std::string(presenceReply) + session + display, remote);
            if (message.starts_with(deviceHello) && !deviceId.empty()) {
                udp_write(socket, std::string(deviceReply) + session + std::string(deviceId) + display, remote);
                if (!directOffer.empty()) udp_write(socket, directOffer, remote);
            }
            if (changed) changed(*peer);
        }
        broadcast(socket, std::string(presenceBye) + session, subnets());
        if (!deviceId.empty()) broadcast(socket, std::string(deviceBye) + session + std::string(deviceId), subnets());
    }
};

struct Control::State {
    std::stop_source stop;
    std::mutex mutex;
    std::condition_variable_any changed;
    std::deque<Action> pending;
    std::atomic_bool paused{};
    bool linked{};
    SocketEvent wake;
};
Control::Control() : state_(std::make_unique<State>()) {}
Control::~Control() = default;
std::stop_token Control::token() const { return state_->stop.get_token(); }
bool Control::paused() const { return state_->paused; }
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
void Control::request(Action action) {
    {
        std::lock_guard lock(state_->mutex);
        if (state_->linked) {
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
                const ControlUpdate& changed, std::unique_ptr<Stream> encrypted = {})
        : socket(std::move(channel)), secured(std::move(encrypted)), control(std::move(shared)) {
        {
            std::lock_guard lock(this->control->state_->mutex);
            this->control->state_->linked = true;
        }
        worker = std::jthread([this, authority, changed](std::stop_token stop) {
            auto& state = *control_ref().state_;
            try {
                run(stop, authority, changed);
            } catch (const Error&) {
                if (!stop.stop_requested() && !state.stop.stop_requested()) {
                    if (state.paused) control_ref().cancel();
                    if (changed) changed(TransferState::disconnected, true);
                }
            }
            std::lock_guard lock(state.mutex);
            state.linked = false;
        });
    }
    Control& control_ref() const { return *control; }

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
            state.paused = command == 'P';
        }
        state.changed.notify_all();
        if (changed) changed(command == 'P' ? TransferState::paused : TransferState::running, remote);
    }

    void finish_stop(Stream& stream, bool authority, bool remote, const ControlUpdate& changed) {
        auto& state = *control->state_;
        {
            std::lock_guard lock(state.mutex);
            state.paused = true;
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
        Stream plain(*socket, stop);
        auto& stream = secured ? *secured : plain;
        stream.use_stop(stop);
        stream.keepalive();
        while (!stop.stop_requested()) {
            const auto event = stream.buffered() ? 1 : incoming.next_event(stop, state.wake.value);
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
                    stream.put(authority ? static_cast<char>(command + ('a' - 'A')) : command);
                    if (!authority) continue;
                    if (command == 'S') {
                        finish_stop(stream, true, false, changed);
                        return;
                    }
                    apply(command, false, changed);
                }
            } else {
                char command{};
                const int count = secured ? static_cast<int>(stream.read_some({&command, 1}, 4s)) :
                                             recv(*socket, &command, 1, 0);
                if (count == 0) {
                    // The data connection owns final success or failure while running.
                    if (state.paused && !state.stop.stop_requested()) {
                        control->cancel();
                        if (changed) changed(TransferState::disconnected, true);
                    }
                    return;
                }
                if (count < 0) {
                    if (WSAGetLastError() == WSAEWOULDBLOCK) continue;
                    fail(L"전송 제어 연결이 끊겼습니다.");
                }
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
    std::jthread worker;
};

namespace {
class Hash {
public:
    Hash() {
        if (BCryptOpenAlgorithmProvider(&algorithm_, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
            fail(L"SHA-256을 초기화할 수 없습니다.");
        if (BCryptCreateHash(algorithm_, &hash_, nullptr, 0, nullptr, 0, 0) < 0) {
            BCryptCloseAlgorithmProvider(algorithm_, 0);
            fail(L"SHA-256을 초기화할 수 없습니다.");
        }
    }
    ~Hash() {
        BCryptDestroyHash(hash_);
        BCryptCloseAlgorithmProvider(algorithm_, 0);
    }
    Hash(const Hash&) = delete;
    Hash& operator=(const Hash&) = delete;
    void add(Data data) {
        if (data.empty()) return;
        if (BCryptHashData(hash_, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())),
                           static_cast<ULONG>(data.size()), 0) < 0)
            fail(L"SHA-256 계산에 실패했습니다.");
    }
    Digest digest() {
        Digest result{};
        if (BCryptFinishHash(hash_, reinterpret_cast<PUCHAR>(result.data()), static_cast<ULONG>(result.size()), 0) < 0)
            fail(L"SHA-256 계산에 실패했습니다.");
        return result;
    }
private:
    BCRYPT_ALG_HANDLE algorithm_{};
    BCRYPT_HASH_HANDLE hash_{};
};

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
    Hash hash;
    for (const auto field : fields) hash.add(field);
    return hash.digest();
}

class DeviceKey {
public:
    explicit DeviceKey(const fs::path& folder) {
        if (BCryptOpenAlgorithmProvider(&algorithm_, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) < 0)
            fail(L"PC 인증 키를 초기화할 수 없습니다.");
        try {
            const auto keyPath = folder / L"device-key.bin";
            if (!load(keyPath)) {
                if (BCryptGenerateKeyPair(algorithm_, &key_, 256, 0) < 0 || BCryptFinalizeKeyPair(key_, 0) < 0)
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
    bool verify(PublicKey key, Digest digest, Proof proof) const {
        BCRYPT_KEY_HANDLE imported{};
        if (BCryptImportKeyPair(algorithm_, nullptr, BCRYPT_ECCPUBLIC_BLOB, &imported, bytes(key), sizeof(key), 0) < 0)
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
        if (algorithm_) BCryptCloseAlgorithmProvider(algorithm_, 0);
    }
    bool load(const fs::path& path) {
        std::ifstream input(path, std::ios::binary);
        if (!input) {
            std::error_code error;
            if (!fs::exists(path, error) && !error) return false;
            fail(L"저장된 PC 인증 키를 열 수 없습니다.");
        }
        std::array<unsigned char, 4096> buffer{};
        input.read(reinterpret_cast<char*>(buffer.data()), buffer.size());
        if (!input.eof() || input.gcount() <= 0) fail(L"저장된 PC 인증 키가 올바르지 않습니다.");
        DATA_BLOB encrypted{static_cast<DWORD>(input.gcount()), buffer.data()}, clear{};
        if (!CryptUnprotectData(&encrypted, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &clear))
            fail(L"저장된 PC 인증 키를 복호화할 수 없습니다.");
        const bool loaded = clear.cbData == sizeof(PrivateKey) &&
            BCryptImportKeyPair(algorithm_, nullptr, BCRYPT_ECCPRIVATE_BLOB, &key_, clear.pbData, clear.cbData, 0) >= 0;
        SecureZeroMemory(clear.pbData, clear.cbData);
        LocalFree(clear.pbData);
        if (!loaded) fail(L"저장된 PC 인증 키가 올바르지 않습니다.");
        return true;
    }
    void save(const fs::path& path) {
        PrivateKey buffer{};
        ULONG written{};
        if (BCryptExportKey(key_, nullptr, BCRYPT_ECCPRIVATE_BLOB, bytes(buffer), sizeof(buffer), &written, 0) < 0 ||
            written != buffer.size()) fail(L"PC 인증 키를 내보낼 수 없습니다.");
        DATA_BLOB clear{written, bytes(buffer)}, encrypted{};
        const bool protectedKey = CryptProtectData(&clear, L"FW3 Transfer", nullptr, nullptr, nullptr,
                                                   CRYPTPROTECT_UI_FORBIDDEN, &encrypted) != FALSE;
        SecureZeroMemory(buffer.data(), buffer.size());
        if (!protectedKey) fail(L"PC 인증 키를 암호화할 수 없습니다.");
        std::error_code error;
        fs::create_directories(path.parent_path(), error);
        const auto temporary = path.parent_path() / (wide(hex_id(new_session())) + L".tmp");
        std::ofstream output(temporary, std::ios::binary);
        output.write(reinterpret_cast<const char*>(encrypted.pbData), encrypted.cbData);
        output.close();
        LocalFree(encrypted.pbData);
        if (output && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH)) return;
        fs::remove(temporary, error);
        BCryptDestroyKey(key_);
        key_ = nullptr;
        if (!load(path)) fail(L"PC 인증 키를 저장할 수 없습니다.");
    }
    BCRYPT_ALG_HANDLE algorithm_{};
    BCRYPT_KEY_HANDLE key_{};
    PublicKey public_{};
};

std::string fingerprint(const PublicKey& key) { return hex_id(digest_of({key})); }

std::string signed_wifi_direct_offer(const DeviceKey& device, std::string_view body) {
    const auto key = device.public_key();
    const auto proof = device.sign(digest_of({wifiDirectOffer, body}));
    return std::string(wifiDirectOffer).append(key.data(), key.size()).append(proof.data(), proof.size()).append(body);
}

std::optional<WifiDirectOffer> verified_wifi_direct_offer(const DeviceKey& device, std::string_view wire) {
    constexpr auto header = wifiDirectOffer.size() + PublicKey{}.size() + Proof{}.size();
    if (wire.size() < header + Session{}.size() + 3) return {};
    PublicKey key{};
    Proof proof{};
    std::copy_n(wire.begin() + wifiDirectOffer.size(), key.size(), key.begin());
    std::copy_n(wire.begin() + wifiDirectOffer.size() + key.size(), proof.size(), proof.begin());
    const auto body = wire.substr(header);
    if (!device.verify(key, digest_of({wifiDirectOffer, body}), proof)) return {};
    auto names = body.substr(Session{}.size());
    const auto first = names.find('\t');
    if (first == names.npos) return {};
    std::uint64_t revision{};
    const auto parsed = std::from_chars(names.data(), names.data() + first, revision);
    if (parsed.ec != std::errc{} || parsed.ptr != names.data() + first) return {};
    names.remove_prefix(first + 1);
    const auto separator = names.find('\t');
    if (separator == names.npos) return {};
    auto name = wide(names.substr(0, separator));
    auto ssid = wide(names.substr(separator + 1));
    if ((!name.empty() && !valid_pc_name(name)) || (!ssid.empty() && !valid_pc_name(ssid)) ||
        names.substr(separator + 1).size() > 32 || (name.empty() && !ssid.empty())) return {};
    return WifiDirectOffer{fingerprint(key), std::string(body.substr(0, Session{}.size())),
                           std::move(name), std::move(ssid), revision};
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
    stream.write(auth.client);
    stream.write(auth.clientNonce);
    stream.read(auth.server);
    stream.read(auth.serverNonce);
    Proof proof{};
    stream.read(proof);
    if ((!expected.empty() && fingerprint(auth.server) != expected) ||
        !key.verify(auth.server, auth.signed_data("FW3 server"), proof))
        fail(L"받는 PC의 인증 키가 일치하지 않습니다.");
    stream.write_number(payload.size());
    stream.write(payload);
    stream.write(key.sign(auth.signed_data("FW3 request", payload)));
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
    stream.write(auth.server, helloDeadline);
    stream.write(auth.serverNonce, helloDeadline);
    stream.write(key.sign(auth.signed_data("FW3 server")), helloDeadline);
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
    if (!key.verify(auth.client, auth.signed_data("FW3 request", request.payload), proof))
        fail(L"보내는 PC를 인증할 수 없습니다.");
    return request;
}

void reply_auth(Stream& stream, const DeviceKey& key, const Authentication& auth, std::string_view decision) {
    stream.write(decision);
    stream.write(key.sign(auth.signed_data("FW3 response", decision)));
}

void finish_response(Stream& stream) {
    stream.finish_writing();
    stream.wait_for_peer_close();
}

void finish_authenticated_response(Stream& stream) {
    if (stream.get(4s) != 'A') fail(L"상대 PC가 수신 응답을 확인하지 않았습니다.");
    finish_response(stream);
}

std::string read_reply(Stream& stream, const DeviceKey& key, const Authentication& auth, size_t length) {
    std::string replyData(length, '\0');
    stream.read(replyData, approvalTime + 5s);
    Proof proof{};
    stream.read(proof);
    if (!key.verify(auth.server, auth.signed_data("FW3 response", replyData), proof))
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

FileChannel open_relay_control(const RelayFileRoute& route, std::stop_token stop, bool waiting,
                               const Session& session) {
    auto channel = open_relay_file(route, stop, waiting);
    auto& stream = *channel.stream;
    if (waiting) {
        const auto request = read_auth(stream, route.key, 0);
        reply_auth(stream, route.key, request.auth, "Y");
        std::array<char, signature.size()> magic{};
        Session received{};
        stream.read(magic, 4s);
        stream.read(received, 4s);
        if (std::string_view(magic.data(), magic.size()) != controlSignature || received != session)
            fail(L"전송 제어 채널의 세션이 일치하지 않습니다.");
        stream.put('C');
    } else {
        const auto auth = request_auth(stream, route.key, route.peer, {});
        if (read_reply(stream, route.key, auth, 1) != "Y")
            fail(L"상대 기기에서 전송 제어를 승인하지 않았습니다.");
        stream.write(controlSignature);
        stream.write(session);
        if (stream.get(4s) != 'C') fail(L"전송 제어 채널을 연결할 수 없습니다.");
    }
    return channel;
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
    Hash hash;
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
std::wstring staging_name(const Digest& id, bool tree = false) {
    constexpr std::wstring_view hex = L"0123456789abcdef";
    std::wstring name = L".fw3-";
    for (unsigned char byte : id) {
        name += hex[byte >> 4];
        name += hex[byte & 15];
    }
    return name + (tree ? L".tree" : L".part");
}
fs::path extended_path(const fs::path& path) {
    const auto normalized = path.lexically_normal().make_preferred().native();
    if (normalized.starts_with(LR"(\\?\)") || normalized.starts_with(LR"(\\.\)")) return normalized;
    if (normalized.starts_with(LR"(\\)")) return LR"(\\?\UNC\)" + normalized.substr(2);
    return LR"(\\?\)" + normalized;
}
size_t read_file(HANDLE file, Bytes bytes) {
    DWORD count = 0;
    if (!ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr))
        system_error(L"파일을 읽을 수 없습니다.", GetLastError());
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
Digest prefix_hash(HANDLE file, std::uint64_t length, Bytes buffer, std::stop_token stop) {
    Hash hash;
    while (length) {
        check_stop(stop);
        const auto size = static_cast<size_t>(std::min<std::uint64_t>(length, buffer.size()));
        const auto read = read_file(file, buffer.first(size));
        if (!read) fail(L"이어받을 데이터의 길이가 변경되었습니다.");
        hash.add(buffer.first(read));
        length -= read;
    }
    return hash.digest();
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
    auto stem = std::wstring(name.substr(0, name.find(L'.')));
    while (!stem.empty() && stem.back() == L' ') stem.pop_back();
    if (!stem.empty()) CharUpperBuffW(stem.data(), static_cast<DWORD>(stem.size()));
    if (stem == L"CON" || stem == L"PRN" || stem == L"AUX" || stem == L"NUL" ||
        stem == L"CONIN$" || stem == L"CONOUT$") return false;
    return !(stem.size() == 4 && (stem.starts_with(L"COM") || stem.starts_with(L"LPT")) &&
             std::wstring_view(L"123456789¹²³").find(stem.back()) != std::wstring_view::npos);
}
fs::path publish(HANDLE file, const fs::path& folder, const fs::path& name, bool tree = false) {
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
        const auto final = folder / filename;
        const auto path = extended_path(final).native();
        const auto bytes = path.size() * sizeof(wchar_t);
        const auto size = offsetof(FILE_RENAME_INFO, FileName) + bytes + sizeof(wchar_t);
        auto storage = std::make_unique<char[]>(size);
        auto* rename = reinterpret_cast<FILE_RENAME_INFO*>(storage.get());
        rename->ReplaceIfExists = FALSE;
        rename->RootDirectory = nullptr;
        rename->FileNameLength = static_cast<DWORD>(bytes);
        std::memcpy(rename->FileName, path.data(), bytes);
        if (SetFileInformationByHandle(file, FileRenameInfo, rename, static_cast<DWORD>(size))) return final;
        const auto error = GetLastError();
        const bool exists = error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS ||
                            (error == ERROR_ACCESS_DENIED && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES);
        if (!exists)
            system_error(L"받은 파일의 이름을 확정할 수 없습니다.", error);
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

void make_tree_directory(const fs::path& path) {
    if (CreateDirectoryW(path.c_str(), nullptr)) return;
    const auto error = GetLastError();
    if (error != ERROR_ALREADY_EXISTS)
        system_error(L"폴더 전송에 필요한 디렉터리를 만들 수 없습니다.", error);
    require_directory(path);
    require_exact_tree_name(path);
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
    std::uint64_t size{};
};

void add_size(std::uint64_t& total, std::uint64_t size) {
    if (size > static_cast<std::uint64_t>(INT64_MAX) - total) fail(L"폴더 전송 크기 한도를 초과했습니다.");
    total += size;
}

Tree scan_tree(const fs::path& root, std::stop_token stop) {
    require_directory(root);
    Tree tree;
    std::error_code error;
    size_t manifestBytes = Digest{}.size();
    for (fs::recursive_directory_iterator it(root, error), end; !error && it != end; it.increment(error)) {
        check_stop(stop);
        const auto& path = it->path();
        if (!valid_name(path.filename().native())) fail(L"폴더 안에 보낼 수 없는 Windows 이름이 있습니다.");
        const auto attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) system_error(L"폴더 항목을 읽을 수 없습니다.", GetLastError());
        if (attributes & FILE_ATTRIBUTE_REPARSE_POINT)
            fail(L"폴더 안의 링크와 연결점은 보낼 수 없습니다.");
        TreeItem item;
        item.path = path.lexically_relative(root);
        item.directory = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (!item.directory) {
            const File file(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                        FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
            const auto info = source_info(file, true);
            item.size = source_size(info);
            item.identity = file_identity(info);
            add_size(tree.size, item.size);
        }
        manifestBytes += 1 + Number{}.size() + utf8(item.path.native()).size() +
                         (item.directory ? 0 : Number{}.size() + sizeof(item.identity));
        if (manifestBytes > maximumManifestBytes || tree.items.size() >= maximumTreeItems)
            fail(L"폴더에 보낼 수 있는 항목 수 또는 경로 크기 한도를 초과했습니다.");
        tree.items.push_back(std::move(item));
    }
    if (error) system_error(L"폴더를 읽을 수 없습니다.", error.value());

    std::ranges::sort(tree.items, tree_order, [](const TreeItem& item) -> const auto& { return item.path.native(); });
    Hash seed;
    seed.add(utf8(computer_name()));
    seed.add(utf8(root.native()));
    const auto rootIdentity = seed.digest();
    tree.manifest.reserve(manifestBytes);
    tree.manifest.append(rootIdentity.data(), rootIdentity.size());
    const auto append_number = [&](std::uint64_t value) {
        const auto encoded = encode_number(value);
        tree.manifest.append(encoded.data(), encoded.size());
    };
    std::wstring_view previous;
    for (const auto& item : tree.items) {
        check_stop(stop);
        if (!previous.empty() && !tree_order(previous, item.path.native()))
            fail(L"대소문자만 다른 이름이 같은 폴더에 있습니다.");
        previous = item.path.native();
        const auto name = utf8(previous);
        tree.manifest += item.directory ? 'D' : 'F';
        append_number(name.size());
        tree.manifest += name;
        if (!item.directory) {
            append_number(item.size);
            tree.manifest.append(reinterpret_cast<const char*>(item.identity.data()), sizeof(item.identity));
        }
    }
    return tree;
}

Digest tree_id(std::string_view name, std::string_view manifest) {
    Hash hash;
    hash.add(encode_number(name.size()));
    hash.add(name);
    hash.add(manifest);
    return hash.digest();
}

fs::path tree_relative(std::string_view encoded) {
    if (encoded.size() > 4 * 32767) fail(L"폴더 전송 경로가 너무 깁니다.");
    const auto name = wide(encoded);
    if (name.size() > 32767) fail(L"폴더 전송 경로가 너무 깁니다.");
    std::wstring_view remaining(name);
    for (;;) {
        const auto separator = remaining.find(L'\\');
        if (!valid_name(remaining.substr(0, separator))) fail(L"잘못된 폴더 전송 경로입니다.");
        if (separator == std::wstring_view::npos) return fs::path(name);
        remaining.remove_prefix(separator + 1);
    }
}

std::vector<TreeItem> parse_tree(std::string_view manifest, std::uint64_t expected, std::stop_token stop) {
    std::vector<TreeItem> items;
    manifest.remove_prefix(Digest{}.size());
    const auto read = [&](size_t size) {
        if (size > manifest.size()) fail(L"잘못된 폴더 목록입니다.");
        const auto value = manifest.substr(0, size);
        manifest.remove_prefix(size);
        return value;
    };
    std::uint64_t total = 0;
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
        items.push_back(std::move(item));
    }
    // Validate Windows names in ordinal order while keeping the payload order sent by the peer.
    std::vector<size_t> ordinals;
    ordinals.reserve(items.size());
    for (size_t index = 0; index < items.size(); ++index) ordinals.push_back(index);
    const auto pathAt = [&](size_t index) -> const std::wstring& { return items[index].path.native(); };
    if (!std::ranges::is_sorted(ordinals, tree_order, pathAt)) std::ranges::sort(ordinals, tree_order, pathAt);
    for (size_t position = 0; position < ordinals.size(); ++position) {
        check_stop(stop);
        const auto index = ordinals[position];
        if (position && !tree_order(pathAt(ordinals[position - 1]), pathAt(index)))
            fail(L"폴더 목록에 중복된 경로가 있습니다.");
        const auto parent = items[index].path.parent_path();
        if (parent.empty()) continue;
        const auto found = std::ranges::lower_bound(ordinals, parent.native(), tree_order, pathAt);
        if (found == ordinals.end() || *found >= index || !items[*found].directory || pathAt(*found) != parent.native())
            fail(L"폴더 목록에서 앞서 선언한 상위 디렉터리를 찾을 수 없습니다.");
    }
    if (total != expected) fail(L"폴더 전송 크기가 목록과 일치하지 않습니다.");
    return items;
}

struct Meter {
    const Progress& progress;
    std::uint64_t total;
    std::wstring_view file{};
    Clock::time_point started{}, updated{}, sampled{};
    std::uint64_t transferred{}, lastSample{};
    double recent{};

    void update(std::uint64_t done, size_t bytes = 0, bool complete = false) {
        if (!progress) return;
        transferred += bytes;
        const auto now = Clock::now();
        if (started == Clock::time_point{}) started = sampled = now;
        if (!complete && now - updated < 100ms) return;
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

std::uint64_t receive_payload(Stream& stream, const File& file, std::uint64_t total, Bytes buffer,
                              std::stop_token stop, Meter& meter, std::uint64_t previous) {
    auto offset = file_size(file);
    if (offset > total) {
        reset_file(file);
        offset = 0;
    }
    stream.write_number(offset);
    if (offset) {
        stream.write(prefix_hash(file, offset, buffer, stop));
        const char action = stream.get(resumeTime);
        if (action == 'R') {
            reset_file(file);
            offset = 0;
        } else if (action != 'C') {
            fail(L"잘못된 이어받기 응답입니다.");
        }
    }
    auto done = offset;
    meter.update(previous + done);
    while (done < total) {
        const auto limit = static_cast<size_t>(std::min<std::uint64_t>(total - done, buffer.size()));
        stream.read(buffer.first(limit));
        write_file(file, buffer.first(limit));
        done += limit;
        meter.update(previous + done, limit);
    }
    if (!FlushFileBuffers(file))
        system_error(L"받은 파일을 디스크에 저장할 수 없습니다.", GetLastError());
    return offset;
}

std::uint64_t send_payload(Stream& stream, const File& file, std::uint64_t total, Bytes buffer,
                           std::stop_token stop, Meter& meter, std::uint64_t previous,
                           std::uint64_t bytesPerSecond) {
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
    const auto block = bytesPerSecond ? std::clamp<std::uint64_t>(bytesPerSecond / 8, 1, buffer.size()) : buffer.size();
    std::mutex rateMutex;
    std::optional<std::condition_variable_any> rateClock;
    if (bytesPerSecond) rateClock.emplace();
    while (done < total) {
        check_stop(stop);
        const auto size = static_cast<size_t>(std::min<std::uint64_t>(total - done, block));
        const auto started = Clock::now();
        const auto count = read_file(file, buffer.first(size));
        if (!count) fail(L"보내는 중에 원본 파일의 길이가 변경되었습니다.");
        if (bytesPerSecond) {
            const auto delay = std::chrono::duration<double>(static_cast<double>(count) / static_cast<double>(bytesPerSecond));
            std::unique_lock lock(rateMutex);
            rateClock->wait_until(lock, stop, started + std::chrono::ceil<Clock::duration>(delay), [] { return false; });
            check_stop(stop);
        }
        stream.write(buffer.first(count));
        done += count;
        meter.update(previous + done, count);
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

Result receive_tree(Stream& stream, const fs::path& folder, const std::wstring& name, const Digest& id,
                    std::uint64_t total, std::stop_token stop, const Progress& progress) {
    const auto length = stream.read_number();
    if (length < Digest{}.size() || length > maximumManifestBytes) fail(L"잘못된 폴더 목록 크기입니다.");
    std::string manifest(static_cast<size_t>(length), '\0');
    stream.read(manifest);
    if (tree_id(utf8(name), manifest) != id) fail(L"폴더 목록의 무결성이 일치하지 않습니다.");
    const auto items = parse_tree(manifest, total, stop);
    const auto staging = extended_path(folder / staging_name(id, true));
    make_tree_directory(staging);
    const File tree(CreateFileW(staging.c_str(), DELETE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if (tree.value == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(tree, &info) ||
        !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        fail(L"폴더를 저장할 임시 디렉터리를 열 수 없습니다.");

    stream.put('M');
    auto buffer = std::make_unique_for_overwrite<char[]>(blockSize);
    Meter meter{progress, total, name};
    meter.update(0);
    std::uint64_t done = 0, resumed = 0;
    for (const auto& item : items) {
        check_stop(stop);
        verify_parents(staging, item.path);
        const auto path = staging / item.path;
        if (item.directory) {
            make_tree_directory(path);
            continue;
        }
        const File file(CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                                    FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        const bool existing = GetLastError() == ERROR_ALREADY_EXISTS;
        require_staging_file(file);
        if (existing) require_exact_tree_name(path);
        meter.file = item.path.native();
        resumed += receive_payload(stream, file, item.size, {buffer.get(), blockSize}, stop, meter, done);
        done += item.size;
    }
    const auto published = publish(tree, folder, name, true);
    meter.update(total, 0, true);
    return {published, total, resumed};
}

Result receive_file(Stream& stream, const fs::path& folder, const std::wstring& name, const Digest& id,
                    std::uint64_t total, std::stop_token stop, const Progress& progress) {
    const auto staging = extended_path(folder / staging_name(id));
    const File file(CreateFileW(staging.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr, OPEN_ALWAYS,
                                FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    require_staging_file(file);
    auto buffer = std::make_unique_for_overwrite<char[]>(blockSize);
    Meter meter{progress, total, name};
    const auto offset = receive_payload(stream, file, total, {buffer.get(), blockSize}, stop, meter, 0);
    const auto published = publish(file, folder, name);
    meter.update(total, 0, true);
    return {published, total, offset, published.filename().native() != name};
}

bool unavailable_error(int error) {
    return error == WSAECONNREFUSED || error == WSAETIMEDOUT || error == WSAEHOSTUNREACH ||
           error == WSAENETUNREACH || error == WSAEHOSTDOWN || error == WSAENETDOWN;
}
[[noreturn]] void connect_error(int error) {
    throw Error{L"상대 PC에 연결할 수 없습니다. (" + std::to_wstring(error) + L")", unavailable_error(error)};
}
std::unique_ptr<Socket> connect_peer(const sockaddr_in& target, std::stop_token stop, bool data) {
    auto socket = std::make_unique<Socket>(SOCK_STREAM);
    if (data) configure_transfer(*socket);
    const BOOL noDelay = TRUE;
    setsockopt(*socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));
    nonblocking(*socket);
    if (connect(*socket, reinterpret_cast<const sockaddr*>(&target), sizeof(target)) == SOCKET_ERROR) {
        const auto error = WSAGetLastError();
        if (error != WSAEWOULDBLOCK) connect_error(error);
        if (!ready(*socket, true, Clock::now() + 4s, stop)) {
            check_stop(stop);
            throw Error{L"상대 PC에 연결할 수 없습니다. 응답 시간이 초과되었습니다.", true};
        }
        int status = 0, length = sizeof(status);
        if (getsockopt(*socket, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&status), &length) != 0)
            system_error(L"연결 상태를 확인할 수 없습니다.", WSAGetLastError());
        if (status) connect_error(status);
    }
    return socket;
}

std::optional<Peer> query_peer(const sockaddr_in& target, std::stop_token stop, std::string_view probeMessage) {
    Socket query(SOCK_DGRAM);
    nonblocking(query);
    const bool queryDevice = probeMessage != presenceProbe;
    const auto prefix = queryDevice ? deviceReply : presenceReply;
    const int probes = queryDevice ? 3 : 1;
    for (int attempt = 0; attempt < probes; ++attempt) {
        check_stop(stop);
        udp_write(query, probeMessage, target);
        const auto deadline = Clock::now() + 250ms;
        while (ready(query, false, deadline, stop)) {
            sockaddr_in remote{};
            std::array<char, 512> buffer{};
            const auto count = udp_read(query, buffer, remote);
            if (count <= 0 || remote.sin_addr.s_addr != target.sin_addr.s_addr || remote.sin_port != target.sin_port)
                continue;
            const std::string_view message(buffer.data(), count);
            if (message.starts_with(prefix)) {
                if (auto peer = presence_peer(message, remote)) return peer;
            }
        }
    }
    return {};
}

using Header = std::array<char, signature.size()>;
struct WaitingConnection {
    std::unique_ptr<Socket> socket;
    sockaddr_in remote{};
    std::optional<Header> header;
};
using WaitingConnections = std::deque<WaitingConnection>;

WaitingConnection take_connection(SOCKET listener) {
    WaitingConnection item;
    int length = sizeof(item.remote);
    const SOCKET accepted = accept(listener, reinterpret_cast<sockaddr*>(&item.remote), &length);
    if (accepted != INVALID_SOCKET) item.socket = std::make_unique<Socket>(accepted);
    return item;
}

std::unique_ptr<Socket> accept_control(SOCKET listener, const sockaddr_in& remote, const Session& key,
                                      std::stop_token stop, WaitingConnections& waiting) {
    const auto deadline = Clock::now() + 4s;
    while (ready(listener, false, deadline, stop)) {
        auto next = take_connection(listener);
        if (!next.socket) continue;
        if (next.remote.sin_addr.s_addr != remote.sin_addr.s_addr) {
            if (waiting.size() < 4) waiting.push_back(std::move(next));
            continue;
        }
        nonblocking(*next.socket);
        const BOOL noDelay = TRUE;
        setsockopt(*next.socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));
        Stream handshake(*next.socket, stop);
        Header magic{};
        Session received{};
        try {
            handshake.read(magic, 1s);
            if (std::string_view(magic.data(), magic.size()) != controlSignature) {
                next.header = magic;
                if (waiting.size() < 4) waiting.push_back(std::move(next));
                continue;
            }
            handshake.read(received, 1s);
            if (received != key) continue;
        } catch (const Error&) {
            check_stop(stop);
            continue;
        }
        handshake.put('C');
        return std::move(next.socket);
    }
    check_stop(stop);
    fail(L"전송 제어 채널에 연결할 수 없습니다.");
}

constexpr size_t originalProtocolBatchLimit = 256;
constexpr size_t planItemHeaderSize = Digest{}.size() + 1 + Number{}.size() * 2;

struct PlannedItem {
    Digest id{};
    std::wstring name;
    std::uint64_t size{};
    bool directory{}, completed{};
};

struct TransferPermit {
    Digest requestDigest;
    std::string deviceId, selection;
    std::wstring sender;
    Clock::time_point expires;
    std::vector<PlannedItem> items;
};
using TransferPermits = std::unordered_map<std::string, TransferPermit>;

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

std::uint64_t staged_bytes(const fs::path& path) {
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) return 0;
    return (static_cast<std::uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
}

std::uint64_t remaining_bytes(const fs::path& folder, const Offer& offer, const Digest& id) {
    const auto staging = extended_path(folder / staging_name(id, offer.directory));
    if (!offer.directory) return offer.size - std::min(offer.size, staged_bytes(staging));
    const auto root = GetFileAttributesW(staging.c_str());
    if (root == INVALID_FILE_ATTRIBUTES || (root & FILE_ATTRIBUTE_REPARSE_POINT)) return offer.size;
    std::uint64_t remaining = offer.size;
    std::error_code error;
    fs::recursive_directory_iterator item(staging, fs::directory_options::skip_permission_denied, error), end;
    while (!error && item != end && remaining) {
        const auto attributes = GetFileAttributesW(item->path().c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            item.disable_recursion_pending();
        else if (!(attributes & FILE_ATTRIBUTE_DIRECTORY))
            remaining -= std::min(remaining, staged_bytes(item->path()));
        item.increment(error);
    }
    return remaining;
}

bool has_space(const fs::path& folder, std::uint64_t required) {
    ULARGE_INTEGER available{};
    if (!GetDiskFreeSpaceExW(extended_path(folder).c_str(), &available, nullptr, nullptr))
        system_error(L"받은 폴더의 여유 공간을 확인할 수 없습니다.", GetLastError());
    return available.QuadPart >= required;
}

void receive_plan(Stream& stream, const fs::path& folder, const sockaddr_in& remote, std::stop_token stop,
                  const Receiver& callbacks, const DeviceKey& device, TransferPermits& permits) {
    const auto request = read_auth(stream, device, maximumManifestBytes);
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
        reply_auth(stream, device, request.auth, previous->second.selection);
        finish_authenticated_response(stream);
        return;
    }
    if (permits.size() >= 64) {
        auto oldest = permits.end();
        for (auto it = permits.begin(); it != permits.end(); ++it) {
            const auto& permit = it->second;
            bool done = true;
            for (size_t index = 0; index < permit.items.size(); ++index) {
                if (permit.selection[index] == 'Y' && !permit.items[index].completed) done = false;
            }
            if (done && (oldest == permits.end() || permit.expires < oldest->second.expires)) oldest = it;
        }
        if (oldest == permits.end()) fail(L"수신 대기 중인 전송이 너무 많습니다.");
        permits.erase(oldest);
    }
    std::vector<Offer> offers;
    std::vector<PlannedItem> items;
    offers.reserve(static_cast<size_t>(count));
    items.reserve(static_cast<size_t>(count));
    const auto address = stream.relay_peer().empty() ? address_text(remote) : L"relay";
    for (size_t index = 0; index < count; ++index) {
        PlannedItem item;
        const auto id = take_field(entries, item.id.size());
        std::copy(id.begin(), id.end(), item.id.begin());
        const auto kind = take_field(entries, 1)[0];
        const auto size = decode_number(take_field(entries, Number{}.size()));
        const auto nameSize = decode_number(take_field(entries, Number{}.size()));
        if ((kind != 'F' && kind != 'T') || size > INT64_MAX || !nameSize || nameSize > maximumNameBytes)
            fail(L"전송 요청에 잘못된 항목이 있습니다.");
        auto name = wide(take_field(entries, static_cast<size_t>(nameSize)));
        if (!valid_name(name)) fail(L"받을 수 없는 Windows 이름입니다.");
        item.name = std::move(name);
        item.size = size;
        item.directory = kind == 'T';
        offers.push_back({address, item.name, size, item.directory, deviceId, sender, stream.path()});
        items.push_back(std::move(item));
    }
    if (!entries.empty()) fail(L"전송 요청 정보가 잘못되었습니다.");
    const auto connected = [&] { return stream.connected(); };
    std::vector<bool> accepted;
    if (callbacks.acceptBatch) accepted = callbacks.acceptBatch(offers, stop, connected);
    else {
        for (const auto& offer : offers) {
            if (!connected() || stop.stop_requested()) break;
            accepted.push_back(callbacks.accept(offer, stop, connected));
        }
    }
    check_stop(stop);
    std::string selection(offers.size(), 'N');
    std::uint64_t required = 0;
    std::set<Digest> checked;
    for (size_t index = 0; index < std::min(accepted.size(), offers.size()); ++index) {
        if (!accepted[index]) continue;
        const auto bytes = checked.insert(items[index].id).second ?
            remaining_bytes(folder, offers[index], items[index].id) : offers[index].size;
        if (required > UINT64_MAX - bytes) required = UINT64_MAX;
        else required += bytes;
        selection[index] = 'Y';
    }
    const bool insufficient = required && !has_space(folder, required);
    if (insufficient) std::ranges::replace(selection, 'Y', 'Z');
    if (!connected()) return;
    const auto lifetime = selection.find('Y') == selection.npos ? 2min : 30min;
    permits.emplace(token, TransferPermit{requestDigest, deviceId, selection, sender, Clock::now() + lifetime,
                                          std::move(items)});
    reply_auth(stream, device, request.auth, selection);
    finish_authenticated_response(stream);
    if (insufficient && callbacks.failed) callbacks.failed(L"받은 폴더의 저장 공간이 부족합니다.");
}

void receive_one(Stream& stream, SOCKET listener, const fs::path& folder, const WaitingConnection& connection,
                 const std::shared_ptr<Control>& control, const Receiver& callbacks, WaitingConnections& waiting,
                 const DeviceKey* device, TransferPermits& permits, const RelayFileRoute* route = nullptr) {
    auto magic = connection.header.value_or(Header{});
    if (!connection.header) stream.read(magic);
    const auto& remote = connection.remote;
    const std::string_view version(magic.data(), magic.size());
    const auto stop = control->token();
    if (version == planSignature && device) {
        receive_plan(stream, folder, remote, stop, callbacks, *device, permits);
        return;
    }
    const bool planned = version == plannedFile || version == plannedTree;
    if (route && !planned) fail(L"중계 전송에는 인증된 파일 전송 요청이 필요합니다.");
    const bool tree = version == treeSignature || version == controlledTree || version == plannedTree;
    const bool modern = version == controlledFile || version == controlledTree || planned;
    if (!tree && !modern && version != signature) fail(L"지원하지 않는 전송 형식입니다.");
    PlannedItem* item = nullptr;
    PermitActivity activity;
    if (planned) {
        if (!device) fail(L"PC 인증 키를 사용할 수 없습니다.");
        const auto request = read_auth(stream, *device, Session{}.size() + Number{}.size());
        std::string_view selection(request.payload);
        const std::string token(take_field(selection, Session{}.size()));
        const auto index = decode_number(take_field(selection, Number{}.size()));
        const auto permit = permits.find(token);
        if (permit == permits.end() || permit->second.expires <= Clock::now() ||
            permit->second.deviceId != fingerprint(request.auth.client) || index >= permit->second.items.size() ||
            permit->second.selection[static_cast<size_t>(index)] != 'Y') {
            reply_auth(stream, *device, request.auth, "N");
            finish_authenticated_response(stream);
            return;
        }
        activity.permit = &permit->second;
        item = &activity.permit->items[static_cast<size_t>(index)];
        if (item->directory != tree) fail(L"승인된 전송 유형과 일치하지 않습니다.");
        reply_auth(stream, *device, request.auth, item->completed ? "D" : "Y");
        if (item->completed) { finish_authenticated_response(stream); return; }
    }
    std::unique_ptr<ControlLink> controls;
    if (modern) {
        Session key{};
        stream.read(key);
        stream.put('T');
        if (route) {
            auto channel = open_relay_control(*route, stop, true, key);
            controls = std::make_unique<ControlLink>(std::move(channel.socket), control, true, callbacks.changed,
                                                     std::move(channel.stream));
        } else {
            controls = std::make_unique<ControlLink>(accept_control(listener, remote, key, stop, waiting),
                                                     control, true, callbacks.changed);
        }
    } else if (tree) {
        stream.put('T');
    }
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
    const Offer offer{address, name, total, tree, activity.permit ? activity.permit->deviceId : std::string{},
                      activity.permit ? activity.permit->sender : address, stream.path()};
    if (item && (item->id != id || item->name != name || item->size != total))
        fail(L"승인된 파일 정보와 일치하지 않습니다.");
    if (!has_space(folder, remaining_bytes(folder, offer, id))) {
        stream.put('Z');
        finish_response(stream);
        if (callbacks.failed) callbacks.failed(L"받은 폴더의 저장 공간이 부족합니다.");
        return;
    }
    if (!item && !callbacks.accept(offer, stop, [&] { return stream.connected(); })) {
        if (!stop.stop_requested() && stream.connected()) {
            stream.put('N');
            finish_response(stream);
        }
        return;
    }
    stream.put('Y');
    if (callbacks.started) callbacks.started(offer);
    if (modern) stream.apply_control(control.get());
    if (callbacks.active) callbacks.active(control, modern);
    const auto result = tree ? receive_tree(stream, folder, name, id, total, stop, callbacks.progress)
                             : receive_file(stream, folder, name, id, total, stop, callbacks.progress);
    if (item) item->completed = true;
    try {
        stream.put('D');
        if (planned && stream.get(8s) != 'A') fail(L"보내는 PC가 저장 완료를 확인하지 않았습니다.");
        finish_response(stream);
    } catch (const Error& problem) {
        if (!stop.stop_requested() && callbacks.failed) callbacks.failed(problem.message);
    }
    if (callbacks.completed) callbacks.completed(result);
}

} // namespace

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
    const auto needed = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), length,
                                            nullptr, 0, nullptr, nullptr);
    if (!needed) fail(L"유니코드 텍스트를 변환할 수 없습니다.");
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
    if (contents.size() > MAXDWORD) fail(L"저장할 설정이 너무 큽니다.");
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
    DWORD written{};
    auto failure = ERROR_SUCCESS;
    if (!WriteFile(file, contents.data(), static_cast<DWORD>(contents.size()), &written, nullptr))
        failure = GetLastError();
    else if (written != contents.size()) failure = ERROR_WRITE_FAULT;
    else if (!FlushFileBuffers(file)) failure = GetLastError();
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

std::vector<Peer> discover(std::stop_token stop, std::span<const Peer> known) {
    Socket socket(SOCK_DGRAM);
    nonblocking(socket);
    allow_broadcast(socket);
    const auto networks = subnets();
    broadcast(socket, deviceProbe, networks);
    broadcast(socket, presenceProbe, networks);
    broadcast(socket, probe, networks);
    std::set<ULONG> targets;
    for (const auto& peer : known) {
        auto target = endpoint(INADDR_ANY);
        if (InetPtonW(AF_INET, peer.address.c_str(), &target.sin_addr) == 1 && other_pc(target, networks))
            targets.insert(target.sin_addr.s_addr);
    }
    const auto queryKnown = [&] {
        for (const auto address : targets) {
            const auto target = endpoint(address);
            udp_write(socket, deviceProbe, target);
            udp_write(socket, presenceProbe, target);
            udp_write(socket, probe, target);
        }
    };
    queryKnown();
    std::vector<Peer> peers;
    const auto start = Clock::now();
    const auto deadline = start + 650ms;
    bool retryKnown = !targets.empty();
    for (;;) {
        if (!ready(socket, false, retryKnown ? start + 300ms : deadline, stop)) {
            if (!retryKnown || stop.stop_requested()) break;
            retryKnown = false;
            queryKnown();
            continue;
        }
        sockaddr_in remote{};
        std::array<char, 512> buffer{};
        const auto count = udp_read(socket, buffer, remote);
        if (count <= 0 || ntohs(remote.sin_port) != port || !other_pc(remote, networks)) continue;
        auto peer = presence_peer({buffer.data(), static_cast<size_t>(count)}, remote);
        if (!peer || !peer->online) continue;
        const auto existing = std::ranges::find(peers, peer->address, &Peer::address);
        if (existing == peers.end()) peers.push_back(std::move(*peer));
        else if (!peer->deviceId.empty() || (existing->deviceId.empty() && !peer->session.empty())) *existing = std::move(*peer);
    }
    std::ranges::sort(peers, [](const Peer& a, const Peer& b) {
        return a.name == b.name ? a.address < b.address : a.name < b.name;
    });
    return peers;
}

namespace {
sockaddr_in send_target(std::wstring_view address) {
    sockaddr_in target = endpoint(INADDR_ANY);
    if (InetPtonW(AF_INET, std::wstring(address).c_str(), &target.sin_addr) != 1)
        fail(L"올바른 IPv4 주소를 입력하세요.");
    if (!is_nearby(target.sin_addr.s_addr, subnets()))
        throw Error{L"같은 IPv4 서브넷의 PC로만 보낼 수 있습니다.", true};
    return target;
}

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

PreparedSource prepare_source(const fs::path& source, std::stop_token stop) {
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
    auto listing = tree ? scan_tree(sourcePath, stop) : Tree{};
    auto file = std::make_unique<File>(tree ? INVALID_HANDLE_VALUE
        : CreateFileW(sourcePath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    const auto info = tree ? BY_HANDLE_FILE_INFORMATION{} : source_info(*file, false);
    const auto total = tree ? listing.size : source_size(info);
    const auto id = tree ? tree_id(name, listing.manifest) : transfer_id(*file, source, info);
    return {sourcePath, filename, name, tree, std::move(listing), std::move(file), total, id};
}

struct Authorization {
    const DeviceKey& key;
    std::string_view expected;
    std::string request;
    Digest id;
};

Result send_item(const sockaddr_in& target, const fs::path& source, std::stop_token stop,
                 const Progress& progress, const SendOptions& options, const std::shared_ptr<Control>& control,
                 const Authorization* authorization = nullptr, const RelayFileRoute* route = nullptr) {
    auto prepared = prepare_source(source, stop);
    const auto& [sourcePath, filename, name, tree, listing, file, total, id] = prepared;
    if (authorization && id != authorization->id) fail(L"승인 후 원본이 바뀌었습니다. 항목을 다시 보내세요.");
    const bool modern = authorization || (options.modern ? *options.modern : query_peer(target, stop, presenceProbe).has_value());
    auto link = route ? open_relay_file(*route, stop) : FileChannel{connect_peer(target, stop, true), {}};
    Stream plain(*link.socket, stop);
    auto& stream = route ? *link.stream : plain;
    std::unique_ptr<ControlLink> controls;
    stream.write(authorization ? (tree ? plannedTree : plannedFile) :
                                  modern ? (tree ? controlledTree : controlledFile) : (tree ? treeSignature : signature));
    if (authorization) {
        const auto auth = request_auth(stream, authorization->key, authorization->expected, authorization->request);
        const auto status = read_reply(stream, authorization->key, auth, 1)[0];
        if (status == 'D') {
            stream.put('A');
            stream.finish_writing();
            if (progress) progress({filename, total, total, 0, 0., 0., 0., true});
            return {source, total, total};
        }
        if (status != 'Y') {
            stream.put('A');
            stream.finish_writing();
            fail(L"상대 PC에서 이전 수신 승인을 찾을 수 없습니다.");
        }
    }
    if (modern) {
        const auto key = new_session();
        stream.write(key);
        if (stream.get(4s) != 'T') fail(L"상대 PC가 전송 제어를 지원하지 않습니다.");
        if (route) {
            auto channel = open_relay_control(*route, stop, false, key);
            controls = std::make_unique<ControlLink>(std::move(channel.socket), control, false, options.changed,
                                                     std::move(channel.stream));
        } else {
            auto channel = connect_peer(target, stop, false);
            Stream handshake(*channel, stop);
            handshake.write(controlSignature);
            handshake.write(key);
            if (handshake.get(4s) != 'C') fail(L"전송 제어 채널을 연결할 수 없습니다.");
            controls = std::make_unique<ControlLink>(std::move(channel), control, false, options.changed);
        }
    } else if (tree) {
        try {
            if (stream.get(4s) != 'T') fail(L"폴더 전송을 시작할 수 없습니다.");
        } catch (const Error&) {
            check_stop(stop);
            fail(L"상대 PC에서 폴더 전송에 응답하지 않았습니다. 양쪽에 FW3 Transfer 1.1 이상을 설치하세요.");
        }
    }
    stream.write(id);
    stream.write_number(total);
    stream.write_number(name.size());
    stream.write(name);
    const char approval = stream.get(approvalTime + 5s);
    if (approval != 'Y') {
        stream.finish_writing();
        if (approval == 'Z') fail(L"받는 PC의 저장 공간이 부족합니다.");
        fail(L"상대 PC가 수신을 거절했습니다.");
    }
    if (options.connected) options.connected(stream.path());
    if (modern) stream.apply_control(control.get());
    auto buffer = std::make_unique_for_overwrite<char[]>(blockSize);
    Meter meter{progress, total, filename};
    meter.update(0);
    std::uint64_t resumed = 0;
    if (tree) {
        stream.write_number(listing.manifest.size());
        stream.write(listing.manifest);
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
            resumed += send_payload(stream, entry, item.size, {buffer.get(), blockSize}, stop, meter, done,
                                    options.bytesPerSecond);
            done += item.size;
        }
    } else {
        resumed = send_payload(stream, *file, total, {buffer.get(), blockSize}, stop, meter, 0, options.bytesPerSecond);
    }
    // Android publishes a received folder through its document provider after writing the staging files.
    const auto commitTime = tree ? resumeTime + std::chrono::seconds(total / (4 * 1024 * 1024)) :
                                   authorization ? 30s : resumeTime;
    if (stream.get(commitTime) != 'D')
        fail(L"상대 PC가 전송 항목의 저장을 완료하지 못했습니다.");
    if (authorization) stream.put('A');
    stream.finish_writing();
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
    const auto control = options.control ? options.control : std::make_shared<Control>();
    std::stop_callback cancel(outer, [&] { control->cancel(); });
    return send_item(send_target(address), source, control->token(), progress, options, control);
}

void send_batch(std::wstring_view address, const std::vector<fs::path>& paths, std::stop_token outer,
                const Progress& progress, const SendOptions& options, const BatchStarted& started,
                const BatchResult& completed) {
    if (paths.empty()) fail(L"보낼 파일 또는 폴더의 경로를 입력하세요.");
    bool useRelay = address == L"relay";
    if (useRelay && !remote::valid_device_id(options.expectedDevice))
        fail(L"중계 전송에 상대 기기의 인증 키가 필요합니다.");
    sockaddr_in target{};
    const auto control = options.control ? options.control : std::make_shared<Control>();
    std::stop_callback cancel(outer, [&] { control->cancel(); });
    const auto stop = control->token();
    const auto identityFolder = options.identityFolder.empty() ? data_folder() : options.identityFolder;
    const auto settings = useRelay ? tunnel::read_settings(identityFolder) :
        options.relayFallback ? relay_settings_for_host(identityFolder) : std::nullopt;
    if (useRelay && !settings) fail(L"외부 연결을 사용하려면 중계 서버를 먼저 설정하세요.");
    if (!useRelay) {
        try { target = send_target(address); }
        catch (const Error& error) {
            if (!error.unavailable || !settings || !remote::valid_device_id(options.expectedDevice)) throw;
            useRelay = true;
        }
    }
    const bool extended = paths.size() > originalProtocolBatchLimit;
    const auto peer = useRelay ? std::optional<Peer>{} : extended ? query_peer(target, stop, extendedBatchProbe) :
                      options.expectedDevice.empty() ? query_peer(target, stop, deviceProbe) : std::optional<Peer>{};
    if (!useRelay && extended && !peer && settings && remote::valid_device_id(options.expectedDevice))
        useRelay = true;
    if (!useRelay && extended && !peer)
        fail(L"256개를 넘는 항목을 한 번에 보내려면 받는 PC에 FW3 Transfer 1.3.1 이상이 필요합니다.");
    if (options.expectedDevice.empty() && !peer) {
        for (size_t index = 0; index < paths.size(); ++index) {
            if (started) started(index);
            const auto result = send_item(target, paths[index], stop, progress, options, control);
            if (completed) completed(index, result);
        }
        return;
    }
    const DeviceKey key(identityFolder);
    const auto expected = options.expectedDevice.empty() ? peer->deviceId : options.expectedDevice;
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
            const auto prepared = prepare_source(paths[index], stop);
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
        auto link = useRelay ? open_relay_file(*route, stop) : FileChannel{connect_peer(target, stop, false), {}};
        Stream plain(*link.socket, stop);
        auto& stream = useRelay ? *link.stream : plain;
        stream.write(planSignature);
        const auto auth = request_auth(stream, key, expected, payload);
        auto decision = read_reply(stream, key, auth, paths.size());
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
                wait_retry(stop, retries);
                if (!useRelay && !query_peer(target, stop, deviceProbe)) {
                    const auto nearby = discover(stop);
                    const auto relocated = std::ranges::find(nearby, expected, &Peer::deviceId);
                    if (relocated != nearby.end()) target = send_target(relocated->address);
                    else if (route) useRelay = true;
                }
            }
        }
    };
    const auto selected = reconnect(approvePlan);
    if (selected.find('Z') != selected.npos) fail(L"받는 PC의 저장 공간이 부족합니다.");
    if (selected.find('Y') == selected.npos) fail(L"상대 PC가 수신을 거절했습니다.");
    for (size_t index = 0; index < paths.size(); ++index) {
        if (selected[index] != 'Y') continue;
        if (started) started(index);
        Authorization authorization{key, expected, token, itemIds[index]};
        append_number(authorization.request, index);
        const auto result = reconnect([&] {
            return send_item(target, paths[index], stop, progress, options, control, &authorization, useRelay ? &*route : nullptr);
        });
        if (completed) completed(index, result);
    }
}

void receive(const fs::path& destination, std::stop_token stop, const Receiver& callbacks) {
    std::error_code error;
    const auto folder = fs::absolute(destination, error);
    if (error) system_error(L"받은 파일 폴더를 열 수 없습니다.", error.value());
    fs::create_directories(extended_path(folder), error);
    if (error) system_error(L"받은 파일 폴더를 만들 수 없습니다.", error.value());
    Socket listener(SOCK_STREAM), discovery(SOCK_DGRAM);
    bind_port(listener);
    bind_port(discovery);
    allow_broadcast(discovery);
    configure_transfer(listener);
    if (listen(listener, 4) != 0) system_error(L"수신을 시작할 수 없습니다.", WSAGetLastError());
    Incoming connections(listener, FD_ACCEPT);
    std::unique_ptr<AdvertisedName> fallback;
    if (!callbacks.name) fallback = std::make_unique<AdvertisedName>(read_pc_name(data_folder()));
    auto& advertised = callbacks.name ? *callbacks.name : *fallback;
    const auto identityFolder = callbacks.identityFolder.empty() ? data_folder() : callbacks.identityFolder;
    const DeviceKey device(identityFolder);
    const auto deviceId = fingerprint(device.public_key());
    std::jthread announcer([&](std::stop_token token) {
        try {
            Presence::run(discovery, token, advertised, callbacks.peerChanged, deviceId, callbacks.ready,
                [&](std::string_view body) { return signed_wifi_direct_offer(device, body); },
                [&](std::string_view wire) {
                    if (!callbacks.wifiDirectChanged) return;
                    try {
                        if (auto offer = verified_wifi_direct_offer(device, wire); offer && offer->deviceId != deviceId)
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
    std::mutex receiveMutex;
    std::jthread relayHost([&](std::stop_token token) {
        tunnel::listen(identityFolder, deviceId, relay::Service::files, token,
            [&](tunnel::Connection& route, const tunnel::Settings& settings) {
                std::unique_lock lock(receiveMutex, std::try_to_lock);
                if (!lock) return;
                WaitingConnection item{std::make_unique<Socket>(route.socket), {}, {}};
                route.release();
                try {
                    const auto control = std::make_shared<Control>();
                    std::stop_callback cancel(token, [&] { control->cancel(); });
                    Stream stream(*item.socket, control->token());
                    stream.protect(true, route.peer, route.direct);
                    const RelayFileRoute peer{settings, device, deviceId, route.peer};
                    receive_one(stream, listener, folder, item, control, callbacks, waiting, &device, permits, &peer);
                } catch (const Error& problem) {
                    if (!token.stop_requested() && callbacks.failed) callbacks.failed(problem.message);
                }
            });
    });
    std::stop_callback stopRelay(stop, [&] { relayHost.request_stop(); });
    while (!stop.stop_requested()) {
        WaitingConnection connection;
        if (waiting.empty()) {
            if (!connections.next(stop)) break;
            connection = take_connection(listener);
        } else {
            connection = std::move(waiting.front());
            waiting.pop_front();
        }
        if (!connection.socket || !is_nearby(connection.remote.sin_addr.s_addr, subnets())) continue;
        try {
            std::unique_lock lock(receiveMutex, std::try_to_lock);
            if (!lock) continue;
            const auto socket = connection.socket->value;
            nonblocking(socket);
            const BOOL noDelay = TRUE;
            setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));
            const auto control = std::make_shared<Control>();
            std::stop_callback cancel(stop, [&] { control->cancel(); });
            Stream stream(socket, control->token());
            receive_one(stream, listener, folder, connection, control, callbacks, waiting, &device, permits);
        } catch (const Error& problem) {
            if (!stop.stop_requested() && callbacks.failed) callbacks.failed(problem.message);
        }
    }
}

namespace {
constexpr unsigned short invitationPort = 47642;

std::optional<RelayInvitation> parse_invitation(std::string_view payload) {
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
    if (!remote::valid_device_id(offer.peer) || !tunnel::valid_endpoint(offer.server, offer.port) ||
        !valid_pc_name(offer.name)) return false;
    auto target = send_target(offer.address);
    target.sin_port = htons(invitationPort);
    const auto socket = connect_peer(target, stop, false);
    const DeviceKey key(identity);
    Stream stream(*socket, stop);
    stream.protect(false, {}, false);
    const auto payload = std::string(offer.hosted ? "H\n" : "P\n") + utf8(offer.server) + '\n' +
                         std::to_string(offer.port) + '\n' + utf8(offer.name);
    const auto auth = request_auth(stream, key, offer.peer, payload);
    if (read_reply(stream, key, auth, 1) != "Y") return false;
    auto credential = offer.hosted ? issueKey() : std::string{};
    relay::Key decoded{};
    if (offer.hosted && !relay::decode_key(credential, decoded)) return false;
    stream.write_number(credential.size());
    stream.write(credential);
    SecureZeroMemory(credential.data(), credential.size());
    return read_reply(stream, key, auth, 1) == "D";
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
            if (size != (invitation->hosted ? 64 : 0)) continue;
            std::string credential(static_cast<size_t>(size), '\0');
            if (size) stream.read(credential, 8s);
            relay::Key decoded{};
            const bool applied = (!size || relay::decode_key(credential, decoded)) && apply(*invitation, credential, stop);
            SecureZeroMemory(credential.data(), credential.size());
            reply_auth(stream, key, request.auth, applied ? "D" : "N");
        } catch (const Error&) {
            if (stop.stop_requested()) break;
        } catch (const std::exception&) {}
    }
}

namespace remote {
namespace {

constexpr auto remoteHandshakeTimeout = 8s;
constexpr std::array protocols{
    std::string_view("FW3 Remote 1"), std::string_view("FW3 Remote 2"),
    std::string_view("FW3 Remote 3"), std::string_view("FW3 Remote 4"),
    std::string_view("FW3 Remote 5"), std::string_view("FW3 Remote 6"),
    std::string_view("FW3 Remote 7"), std::string_view("FW3 Remote 8"),
    std::string_view("FW3 Remote A"), std::string_view("FW3 Remote B"),
    std::string_view("FW3 Remote C"), std::string_view("FW3 Remote D"),
    std::string_view("FW3 Remote E"), std::string_view("FW3 Remote F"),
    std::string_view("FW3 Remote G"), std::string_view("FW3 Remote H"),
    std::string_view("FW3 Remote I"), std::string_view("FW3 Remote J"),
    std::string_view("FW3 Remote K"), std::string_view("FW3 Remote L"),
    std::string_view("FW3 Remote M"), std::string_view("FW3 Remote N"),
    std::string_view("FW3 Remote O"), std::string_view("FW3 Remote P"),
    std::string_view("FW3 Remote Q"), std::string_view("FW3 Remote R"),
    std::string_view("FW3 Remote S"), std::string_view("FW3 Remote T"),
    std::string_view("FW3 Remote U"), std::string_view("FW3 Remote V"),
    std::string_view("FW3 Remote W"), std::string_view("FW3 Remote X"),
    std::string_view("FW3 Remote Z"), std::string_view("FW3 Remote a"),
    std::string_view("FW3 Remote b"), std::string_view("FW3 Remote c"),
    std::string_view("FW3 Remote d"), std::string_view("FW3 Remote e"),
    std::string_view("FW3 Remote f"), std::string_view("FW3 Remote g"),
    std::string_view("FW3 Remote l"), std::string_view("FW3 Remote m"),
    std::string_view("FW3 Remote n"), std::string_view("FW3 Remote o")};

constexpr unsigned codecSwitchProtocol = 4, cursorProtocol = 8, audioProtocol = 12, nativeVideoProtocol = 16;
constexpr unsigned videoRateProtocol = 20, lowRateProtocol = 24, frameMetricsProtocol = 28;
constexpr unsigned clipboardProtocol = 32, inputStatusProtocol = 36, timedVideoProtocol = 40;
constexpr unsigned highGameRateProtocol = 44;
constexpr std::string_view controlProtocol = "FW3 Remote Y";
constexpr std::string_view mobileDisplayProtocol = "FW3 Remote h";
constexpr std::string_view gameProtocol = "FW3 Remote i";
constexpr std::string_view gameAvProtocol = "FW3 Remote j";
constexpr std::string_view gameMetricsProtocol = "FW3 Remote k";
constexpr std::string_view mobileTimingProtocol = "FW3 Remote p";
constexpr std::string_view highGameProtocol = "FW3 Remote q";
static_assert(controlProtocol.size() == protocols.front().size());
static_assert(mobileDisplayProtocol.size() == protocols.front().size());
static_assert(gameProtocol.size() == protocols.front().size());
struct UnsupportedRemoteProtocol {};

std::array<char, 6> mode_bytes(Mode mode) {
    const auto scale = mode.displayScale | (mode.singleDisplay ? 0x8000u : 0u);
    return {static_cast<char>(mode.width & 0xff), static_cast<char>(mode.width >> 8),
            static_cast<char>(mode.height & 0xff), static_cast<char>(mode.height >> 8),
            static_cast<char>(scale & 0xff), static_cast<char>(scale >> 8)};
}

Mode read_mode(const std::array<char, 6>& bytes) {
    return {static_cast<std::uint16_t>(decode_number({bytes.data(), 2})),
            static_cast<std::uint16_t>(decode_number({bytes.data() + 2, 2}))};
}

Digest remote_proof(std::string_view version, std::string_view role, const TlsStream& tls,
                    const Authentication& auth, Data mode) {
    return digest_of({version, role, tls.binding(), auth.client, auth.server, auth.clientNonce,
                      auth.serverNonce, mode});
}

void authenticate_viewer(TlsStream& tls, const DeviceKey& key, std::string_view expectedId,
                         Mode mode, unsigned protocol) {
    Authentication auth;
    auth.client = key.public_key();
    auth.clientNonce = new_session();
    const auto fields = mode_bytes(mode);
    const auto dimensions = std::span(fields).first(mode.displayScale ? 6 : 4);
    const auto version = mode.view == View::game ? (protocol == frameMetricsProtocol ? gameMetricsProtocol :
        protocol >= videoRateProtocol ? gameAvProtocol : gameProtocol) :
        mode.displayScale ? (protocol == timedVideoProtocol ? mobileTimingProtocol : mobileDisplayProtocol) :
        mode.view == View::control ? controlProtocol : protocols[protocol +
        (mode.codec == Codec::h264 ? 2 : 0) + (mode.view == View::current ? 1 : 0)];
    try {
        tls.write(version);
        tls.write(auth.client);
        tls.write(auth.clientNonce);
        tls.write(dimensions);
        tls.read(auth.server);
    }
    catch (const TlsPeerClosed&) {
        if (protocol) throw UnsupportedRemoteProtocol{};
        throw;
    }
    catch (const StreamTimeout&) { throw; }
    catch (const Error& error) {
        if (protocol && error.interrupted) throw UnsupportedRemoteProtocol{};
        throw;
    }
    tls.read(auth.serverNonce);
    Proof proof{};
    tls.read(proof);
    const auto id = fingerprint(auth.server);
    if (id != expectedId || !key.verify(auth.server, remote_proof(version, "host", tls, auth, dimensions), proof))
        fail(L"등록한 원격 PC의 인증 키가 일치하지 않습니다.");
    tls.write(key.sign(remote_proof(version, "viewer", tls, auth, dimensions)));
}

struct RemotePeer {
    std::string id;
    Mode mode;
    unsigned protocol;
};

RemotePeer authenticate_host(TlsStream& tls, const DeviceKey& key) {
    std::array<char, protocols.front().size()> versionBytes{};
    tls.read(versionBytes);
    const std::string_view version(versionBytes.data(), versionBytes.size());
    const auto selected = std::ranges::find(protocols, version);
    const bool control = version == controlProtocol;
    const bool mobileTiming = version == mobileTimingProtocol;
    const bool mobileDisplay = mobileTiming || version == mobileDisplayProtocol;
    const bool highGame = version == highGameProtocol;
    const bool gameMetrics = highGame || version == gameMetricsProtocol;
    const bool gameAv = gameMetrics || version == gameAvProtocol;
    const bool game = gameAv || version == gameProtocol;
    if (!control && !mobileDisplay && !game && selected == protocols.end()) fail(L"지원하지 않는 원격 접속 버전입니다.");
    Authentication auth;
    tls.read(auth.client);
    tls.read(auth.clientNonce);
    std::array<char, 6> fields{};
    const auto dimensions = std::span(fields).first(mobileDisplay ? 6 : 4);
    tls.read(dimensions);
    auto mode = read_mode(fields);
    const auto preset = highGame ? highGameRateProtocol : gameMetrics ? frameMetricsProtocol : gameAv ? videoRateProtocol :
        game ? nativeVideoProtocol : mobileTiming ? timedVideoProtocol : mobileDisplay ? videoRateProtocol :
        control ? 0 : selected - protocols.begin();
    if (mobileDisplay) {
        mode.codec = Codec::h264;
        const auto scale = decode_number({fields.data() + 4, 2});
        mode.displayScale = static_cast<std::uint16_t>(scale & 0x7fff);
        mode.singleDisplay = (scale & 0x8000) != 0;
        if (!mode.displayScale) fail(L"화면 배율을 지정하세요.");
    }
    if (game) {
        mode.view = View::game;
        mode.codec = Codec::h264;
        if (highGame && !valid_game_resolution(mode.width, mode.height))
            fail(L"지원하지 않는 게임 화면 해상도입니다.");
    } else if (control) mode.view = View::control;
    else if (preset & 1) mode.view = View::current;
    if (preset & 2) mode.codec = Codec::h264;
    if (!mode.valid()) fail(L"지원하지 않는 원격 화면 해상도입니다.");
    auth.server = key.public_key();
    auth.serverNonce = new_session();
    tls.write(auth.server);
    tls.write(auth.serverNonce);
    tls.write(key.sign(remote_proof(version, "host", tls, auth, dimensions)));
    Proof proof{};
    tls.read(proof);
    if (!key.verify(auth.client, remote_proof(version, "viewer", tls, auth, dimensions), proof))
        fail(L"원격 접속을 요청한 PC를 인증할 수 없습니다.");
    return {fingerprint(auth.client), mode, static_cast<unsigned>(preset) & ~3u};
}

std::size_t payload_limit(Message type, bool fromHost) {
    switch (type) {
    case Message::frame: if (fromHost) return maximumFrame; break;
    case Message::measuredFrame: if (fromHost) return maximumFrame + sizeof(FrameMeasurements); break;
    case Message::audioSamples: if (fromHost) return audioPacketBytes; break;
    case Message::status: if (fromHost) return 1024; break;
    case Message::switchCodec:
    case Message::videoRate: return 1;
    case Message::audioControl: if (!fromHost) return 1; break;
    case Message::audioStatus:
    case Message::cursorShape: if (fromHost) return 1; break;
    case Message::pointer: if (!fromHost) return 4; break;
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
           type == Message::gamepad || type == Message::gamepadStatus;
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
    bool game{};
    bool startingGame{};
    unsigned protocol{};
    ConnectionPath path{ConnectionPath::lan};
    TlsStream tls;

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
    if (displayScale) {
        if (view != View::extended || codec != Codec::h264 || displayScale < 100 || displayScale > 300 ||
            displayScale % 25) return false;
        const auto shorter = std::min(width, height), longer = std::max(width, height);
        return (shorter == 1248 && longer == 1972) || (shorter == 936 && longer == 1478) ||
               (shorter == 1848 && longer == 2448) || (shorter == 1386 && longer == 1836);
    }
    if (singleDisplay) return false;
    if (view == View::control) return width == 0 && height == 0;
    if (view == View::game && codec != Codec::h264) return false;
    return width >= 320 && height >= 200 && !(width % 2) && !(height % 2) && width <= 3840 && height <= 2160;
}

bool valid_device_id(std::string_view id) {
    return id.size() == deviceIdSize && id.find_first_not_of("0123456789abcdef") == id.npos;
}

std::string device_id(const fs::path& identityFolder) {
    return fingerprint(DeviceKey(identityFolder).public_key());
}

Channel::Channel(std::unique_ptr<State> state) : state_(std::move(state)) {}
Channel::~Channel() = default;
void Channel::stop() noexcept { state_->disconnect(); }
ConnectionPath Channel::connection_path() const noexcept { return state_->path; }
bool Channel::can_switch_codec() const noexcept { return !state_->game && state_->protocol >= codecSwitchProtocol; }
bool Channel::can_receive_cursor() const noexcept { return !state_->game && state_->protocol >= cursorProtocol; }
bool Channel::can_stream_audio() const noexcept {
    return state_->protocol >= (state_->game ? videoRateProtocol : audioProtocol);
}
bool Channel::can_receive_native_video() const noexcept { return state_->protocol >= nativeVideoProtocol; }
bool Channel::can_change_video_rate() const noexcept { return state_->protocol >= videoRateProtocol; }
bool Channel::shares_clipboard() const noexcept { return !state_->game && state_->protocol >= clipboardProtocol; }
bool Channel::reports_input_status() const noexcept { return !state_->game && state_->protocol >= inputStatusProtocol; }
bool Channel::measures_frames() const noexcept { return state_->protocol == frameMetricsProtocol || has_frame_timing(); }
bool Channel::has_frame_timing() const noexcept {
    return state_->protocol >= timedVideoProtocol || (state_->game && state_->protocol == frameMetricsProtocol);
}
bool Channel::supports_4k_low_rates(unsigned width, unsigned height) const noexcept {
    return state_->protocol >= lowRateProtocol && width == 3840 && height == 2160;
}
bool Channel::supports_game_display_options() const noexcept {
    return state_->game && state_->protocol == highGameRateProtocol;
}

void Channel::send(Message type, std::span<const char> payload) {
    if ((type == Message::clipboard && !shares_clipboard()) ||
        (type == Message::inputStatus && !reports_input_status()) ||
        (game_message(type) && !state_->game) ||
        (game_clock_message(type) && !(state_->game && has_frame_timing())) ||
        payload.size() > payload_limit(type, state_->server)) fail(L"원격 접속 메시지가 너무 큽니다.");
    const MessageDeadline deadline(state_->sendEnd, type == Message::frame ? 5s : stalled);
    const auto size = encode_number(payload.size());
    const std::array<char, 5> header{static_cast<char>(type), size[0], size[1], size[2], size[3]};
    const auto sendRecord = [&](auto& record) {
        std::ranges::copy(header, record.begin());
        std::ranges::copy(payload, record.begin() + header.size());
        state_->tls.write(std::span(record).first(header.size() + payload.size()));
    };
    if (payload.size() <= 8) {
        std::array<char, 13> record;
        sendRecord(record);
    } else if (type == Message::audioSamples) {
        std::array<char, 5 + audioPacketBytes> record;
        sendRecord(record);
    } else {
        state_->tls.write(header);
        state_->tls.write(payload);
    }
}

void Channel::send_measured_frame(std::span<const char> payload, const FrameMeasurements& measurements,
                                  Clock::time_point sendStart) {
    if (!state_->server || !measures_frames() || payload.empty() || payload.size() > maximumFrame)
        fail(L"원격 영상 측정 데이터를 보낼 수 없습니다.");
    const MessageDeadline deadline(state_->sendEnd, 5s);
    const bool timed = has_frame_timing();
    const auto prefix = timed ? sizeof(TimedFrameHeader) : sizeof(measurements);
    const auto size = encode_number(payload.size() + prefix);
    std::array<char, 5 + sizeof(TimedFrameHeader)> header{static_cast<char>(timed ? Message::timedFrame : Message::measuredFrame),
        size[0], size[1], size[2], size[3]};
    if (timed) {
        const TimedFrameHeader timing{measurements, monotonic_microseconds(sendStart)};
        std::memcpy(header.data() + 5, &timing, sizeof(timing));
    } else std::memcpy(header.data() + 5, measurements.data(), sizeof(measurements));
    state_->tls.write(std::span(header).first(5 + prefix));
    state_->tls.write(payload);
}

Message Channel::receive(std::vector<char>& payload, std::chrono::microseconds* bodyRead) {
    const MessageDeadline deadline(state_->receiveEnd, state_->startingGame ? 40s : stalled);
    std::array<char, 5> header{};
    state_->tls.read(header);
    const auto length = decode_number({header.data() + 1, 4});
    const auto type = static_cast<Message>(static_cast<unsigned char>(header[0]));
    if ((type == Message::measuredFrame && (has_frame_timing() || !measures_frames() || length <= sizeof(FrameMeasurements))) ||
        (type == Message::timedFrame && (!has_frame_timing() || length <= sizeof(TimedFrameHeader))))
        fail(L"원격 영상 측정 데이터가 올바르지 않습니다.");
    if ((type == Message::clipboard && !shares_clipboard()) ||
        (type == Message::inputStatus && !reports_input_status()) ||
        (game_message(type) && !state_->game) ||
        (game_clock_message(type) && !(state_->game && has_frame_timing())) ||
        length > payload_limit(type, !state_->server)) fail(L"원격 접속 메시지가 너무 큽니다.");
    const auto begin = bodyRead ? Clock::now() : Clock::time_point{};
    payload.resize(static_cast<std::size_t>(length));
    state_->tls.read(payload);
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
    if (message == Message::denied) fail(L"상대 PC에서 이 기기의 원격 제어를 허용하세요.");
    if (message == Message::status) throw Error{wide({payload.data(), payload.size()})};
    if (message != Message::ready) fail(L"원격 화면을 시작할 수 없습니다.");
    if (!can_receive_native_video()) return requested;
    if (payload.size() != (requested.displayScale ? 6u : 4u)) fail(L"상대 PC가 원격 영상 해상도를 보내지 않았습니다.");
    const auto dimension = [&](unsigned offset) {
        return static_cast<std::uint16_t>(static_cast<unsigned char>(payload[offset]) |
            (static_cast<unsigned>(static_cast<unsigned char>(payload[offset + 1])) << 8));
    };
    const Mode encoded{dimension(0), dimension(2), requested.view, requested.codec,
                       requested.displayScale ? dimension(4) : static_cast<std::uint16_t>(0), requested.singleDisplay};
    if (!encoded.valid() || encoded.width > requested.width || encoded.height > requested.height)
        fail(L"상대 PC가 올바르지 않은 원격 영상 해상도를 보냈습니다.");
    return encoded;
}

std::unique_ptr<Channel> connect(std::wstring_view address, std::string_view expectedId,
                                 const fs::path& identityFolder, Mode mode, std::stop_token stop, bool measure,
                                 bool timedVideo) {
    if (!mode.valid()) fail(L"지원하지 않는 모니터 해상도입니다.");
    if (!valid_device_id(expectedId)) fail(L"접속할 PC의 인증 키가 필요합니다.");
    const DeviceKey key(identityFolder);
    const bool game = mode.view == View::game;
    if (game && address == L"relay") fail(L"게임 호스트의 로컬 IPv4 주소를 입력하세요.");
    auto settings = address == L"relay" ? tunnel::read_settings(identityFolder) : std::nullopt;
    if (address == L"relay" && !settings) fail(L"외부 연결을 사용하려면 중계 서버를 먼저 설정하세요.");
    bool protocolRetry = false;
    auto path = ConnectionPath::lan;
    const auto openSocket = [&]() -> std::unique_ptr<Socket> {
        if (!settings) {
            try {
                auto target = send_target(address);
                target.sin_port = htons(game ? gamePort : port);
                return connect_peer(target, stop, false);
            } catch (const Error& error) {
                if (game || !error.unavailable || stop.stop_requested()) throw;
                settings = relay_settings_for_host(identityFolder);
                if (!settings) throw;
            }
        }
        const auto local = fingerprint(key.public_key());
        const auto deadline = Clock::now() + (protocolRetry ? 750ms : 1800ms);
        for (;;) {
            auto route = tunnel::open(*settings, local, relay::Role::dial, relay::Service::remote, expectedId, stop);
            if (route.status == relay::Reply::paired) {
                path = route.direct ? ConnectionPath::direct : ConnectionPath::relay;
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
    const auto open = [&](unsigned protocol) {
        auto state = std::make_unique<Channel::State>(openSocket(), stop, false);
        authenticate_viewer(state->tls, key, expectedId, mode, protocol);
        state->handshakeEnd.reset();
        state->protocol = protocol;
        state->game = game;
        state->path = path;
        return std::unique_ptr<Channel>(new Channel(std::move(state)));
    };
    if (mode.view == View::control) return open(0);
    if (game) {
        if (timedVideo) {
            try { return open(frameMetricsProtocol); }
            catch (const UnsupportedRemoteProtocol&) { if (stop.stop_requested()) throw; }
        }
        try { return open(videoRateProtocol); }
        catch (const UnsupportedRemoteProtocol&) { if (stop.stop_requested()) throw; }
        try { return open(nativeVideoProtocol); }
        catch (const UnsupportedRemoteProtocol&) { fail(L"상대 PC에서 FW3 게임 호스트를 실행하세요."); }
    }
    if (mode.displayScale) {
        if (timedVideo) {
            try { return open(timedVideoProtocol); }
            catch (const UnsupportedRemoteProtocol&) { if (stop.stop_requested()) throw; protocolRetry = true; }
        }
        try { return open(videoRateProtocol); }
        catch (const UnsupportedRemoteProtocol&) { fail(L"상대 PC의 FW3 Transfer를 업데이트하세요."); }
    }
    if (measure) {
        try { return open(frameMetricsProtocol); }
        catch (const UnsupportedRemoteProtocol&) {
            protocolRetry = true;
            if (stop.stop_requested()) fail(L"원격 접속을 취소했습니다.");
        }
    }
    for (const auto protocol : {timedVideoProtocol, inputStatusProtocol, clipboardProtocol, lowRateProtocol, videoRateProtocol, nativeVideoProtocol, audioProtocol,
                               cursorProtocol, codecSwitchProtocol}) {
        if (protocol == timedVideoProtocol && !timedVideo) continue;
        try { return open(protocol); }
        catch (const UnsupportedRemoteProtocol&) {
            protocolRetry = true;
            if (stop.stop_requested()) fail(L"원격 접속을 취소했습니다.");
        }
    }
    return open(0);
}

void listen(const fs::path& identityFolder, std::stop_token stop, const HostCallbacks& callbacks) {
    if (!callbacks.allowed || !callbacks.session) return;
    const DeviceKey key(identityFolder);
    Socket listener(SOCK_STREAM);
    const BOOL enabled = TRUE;
    if (setsockopt(listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&enabled),
                   sizeof(enabled)) != 0)
        system_error(L"원격 접속 수신 포트를 설정할 수 없습니다.", WSAGetLastError());
    const auto local = endpoint(INADDR_ANY, callbacks.gamesOnly ? gamePort : port);
    if (bind(listener, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) != 0 || ::listen(listener, 4) != 0)
        system_error(callbacks.gamesOnly ? L"게임 수신 포트 47645를 열 수 없습니다." :
            L"원격 접속 수신 포트 47640을 열 수 없습니다.", WSAGetLastError());
    Incoming connections(listener, FD_ACCEPT);
    std::mutex activeSession;
    const auto serve = [&](std::unique_ptr<Socket> socket, std::stop_token sessionStop,
                           ConnectionPath path, std::string_view relayPeer) {
        bool authorized = false;
        try {
            nonblocking(*socket);
            setsockopt(*socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&enabled), sizeof(enabled));
            auto state = std::make_unique<Channel::State>(std::move(socket), sessionStop, true);
            const auto [id, mode, protocol] = authenticate_host(state->tls, key);
            state->game = mode.view == View::game;
            state->handshakeEnd.reset();
            state->protocol = protocol;
            state->path = path;
            Channel channel(std::move(state));
            std::unique_lock lock(activeSession, std::try_to_lock);
            if (callbacks.gamesOnly != (mode.view == View::game) ||
                (!relayPeer.empty() && id != relayPeer) || !lock || !callbacks.allowed(id)) {
                channel.send(Message::denied);
                return;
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
        if (callbacks.gamesOnly) return;
        const auto id = fingerprint(key.public_key());
        tunnel::listen(identityFolder, id, relay::Service::remote, token,
            [&](tunnel::Connection& route, const tunnel::Settings&) {
                auto socket = std::make_unique<Socket>(route.socket);
                route.release();
                serve(std::move(socket), token, route.direct ? ConnectionPath::direct : ConnectionPath::relay, route.peer);
            });
    });
    std::stop_callback stopRelay(stop, [&] { relayHost.request_stop(); });
    if (callbacks.ready) callbacks.ready();
    while (!stop.stop_requested()) {
        sockaddr_in peer{};
        int addressSize = sizeof(peer);
        const auto accepted = accept(listener, reinterpret_cast<sockaddr*>(&peer), &addressSize);
        if (accepted == INVALID_SOCKET) {
            if (WSAGetLastError() != WSAEWOULDBLOCK) system_error(L"원격 접속 수신에 실패했습니다.", WSAGetLastError());
            if (!connections.next(stop)) break;
            continue;
        }
        auto socket = std::make_unique<Socket>(accepted);
        if (!is_nearby(peer.sin_addr.s_addr, subnets())) continue;
        serve(std::move(socket), stop, ConnectionPath::lan, {});
    }
}

} // namespace remote
} // namespace fw3::transfer
