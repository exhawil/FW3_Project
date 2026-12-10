#include "presence.hpp"
#include "../presence_protocol.hpp"
#include "../transfer.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <gio/gio.h>
#include <ifaddrs.h>
#include <linux/rtnetlink.h>
#include <net/if.h>
#include <openssl/rand.h>

namespace fw3::transfer::linux_host {
namespace {

struct NetworkAddress {
    in_addr ip{}, mask{};
    unsigned interface{};
};

sockaddr_in endpoint(in_addr address) {
    sockaddr_in result{};
    result.sin_family = AF_INET;
    result.sin_port = htons(fw3::transfer::port);
    result.sin_addr = address;
    return result;
}

bool usable_label(std::string_view value) {
    return !value.empty() && value.size() <= 48 && g_utf8_validate(value.data(), value.size(), nullptr) &&
        std::ranges::none_of(value, [](unsigned char character) { return character < 32 || character == 127; });
}
}

struct Presence::State {
    std::string address, name, id;
    std::string session;
    NetworkAddress lan{};
    Fd udp, changes;
    char profile;
    bool active{};

    State(EVP_PKEY* identity, std::string address, std::string name, bool login)
        : address(std::move(address)), name(std::move(name)), id(fingerprint(identity)), session(16, '\0'),
          udp(::socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0)),
          changes(::socket(AF_NETLINK, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, NETLINK_ROUTE)),
          profile(login ? presence::linuxLogin : presence::linuxDesktop) {
        if (this->name.empty()) {
            char hostname[256]{};
            if (gethostname(hostname, sizeof(hostname) - 1) == 0) this->name = hostname;
            if (!usable_label(this->name)) this->name = "FW3 Linux";
        }
        if (!usable_label(this->name))
            throw std::runtime_error("Device names must be nonempty UTF-8 and at most 48 bytes");
        sockaddr_nl subscription{};
        subscription.nl_family = AF_NETLINK;
        subscription.nl_groups = RTMGRP_LINK | RTMGRP_IPV4_IFADDR;
        const auto local = endpoint({});
        const int yes = 1;
        if (udp.get() < 0 || changes.get() < 0 ||
            setsockopt(udp.get(), SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes)) < 0 ||
            setsockopt(udp.get(), IPPROTO_IP, IP_PKTINFO, &yes, sizeof(yes)) < 0 ||
            bind(udp.get(), reinterpret_cast<const sockaddr*>(&local), sizeof(local)) < 0 ||
            bind(changes.get(), reinterpret_cast<const sockaddr*>(&subscription), sizeof(subscription)) < 0 ||
            RAND_bytes(reinterpret_cast<unsigned char*>(session.data()), session.size()) != 1)
            throw std::runtime_error("Cannot initialize FW3 device discovery");
        refresh();
    }

    std::string packet(std::string_view prefix) const {
        auto result = std::string(prefix) + session + id;
        if (prefix != presence::deviceBye) result += std::string("1\t" FW3_LINUX_VERSION "\t") + profile + '\t' + name;
        return result;
    }

    void refresh() {
        ifaddrs* result{};
        if (getifaddrs(&result) != 0) throw std::runtime_error("Cannot enumerate IPv4 interfaces");
        Handle<ifaddrs, freeifaddrs> entries(result);
        in_addr wanted{};
        inet_pton(AF_INET, address.c_str(), &wanted);
        lan = {};
        for (auto* p = result; p; p = p->ifa_next) {
            if (!p->ifa_addr || !p->ifa_netmask || p->ifa_addr->sa_family != AF_INET ||
                (p->ifa_flags & (IFF_UP | IFF_BROADCAST | IFF_LOOPBACK)) != (IFF_UP | IFF_BROADCAST)) continue;
            const auto ip = reinterpret_cast<const sockaddr_in*>(p->ifa_addr)->sin_addr;
            const auto mask = reinterpret_cast<const sockaddr_in*>(p->ifa_netmask)->sin_addr;
            if (!ip.s_addr || !mask.s_addr) continue;
            if (ip.s_addr == wanted.s_addr) {
                lan = {ip, mask, if_nametoindex(p->ifa_name)};
                break;
            }
        }
    }

    void send(const NetworkAddress& source, sockaddr_in destination, std::string_view data) const {
        if (!source.interface || data.empty()) return;
        iovec content{const_cast<char*>(data.data()), data.size()};
        alignas(cmsghdr) std::array<char, CMSG_SPACE(sizeof(in_pktinfo))> options{};
        msghdr message{};
        message.msg_name = &destination;
        message.msg_namelen = sizeof(destination);
        message.msg_iov = &content;
        message.msg_iovlen = 1;
        message.msg_control = options.data();
        message.msg_controllen = options.size();
        auto* header = CMSG_FIRSTHDR(&message);
        header->cmsg_level = IPPROTO_IP;
        header->cmsg_type = IP_PKTINFO;
        header->cmsg_len = CMSG_LEN(sizeof(in_pktinfo));
        in_pktinfo route{};
        route.ipi_ifindex = static_cast<int>(source.interface);
        route.ipi_spec_dst = source.ip;
        std::memcpy(CMSG_DATA(header), &route, sizeof(route));
        sendmsg(udp.get(), &message, MSG_DONTWAIT);
    }

    void announce(std::string_view prefix) const {
        send(lan, endpoint({lan.ip.s_addr | ~lan.mask.s_addr}), packet(prefix));
    }
};

Presence::Presence(EVP_PKEY* identity, std::string address, std::string name, bool login)
    : state_(std::make_unique<State>(identity, std::move(address), std::move(name), login)) {}

Presence::~Presence() {
    if (state_->active) {
        try { state_->announce(presence::deviceBye); }
        catch (const std::exception&) {}
    }
}

int Presence::socket() const { return state_->udp.get(); }
int Presence::network_changes() const { return state_->changes.get(); }

void Presence::start() {
    state_->active = true;
    state_->announce(presence::versionHello);
}

void Presence::network_changed() {
    std::array<char, 8192> buffer{};
    while (recv(state_->changes.get(), buffer.data(), buffer.size(), MSG_DONTWAIT) > 0) {}
    const auto lan = state_->lan;
    state_->refresh();
    if (lan.ip.s_addr != state_->lan.ip.s_addr || lan.mask.s_addr != state_->lan.mask.s_addr ||
        lan.interface != state_->lan.interface)
        state_->announce(presence::versionHello);
}

void Presence::receive() {
    sockaddr_in sender{};
    std::array<char, 512> buffer{};
    iovec content{buffer.data(), buffer.size()};
    alignas(cmsghdr) std::array<char, CMSG_SPACE(sizeof(in_pktinfo))> options{};
    msghdr message{};
    message.msg_name = &sender;
    message.msg_namelen = sizeof(sender);
    message.msg_iov = &content;
    message.msg_iovlen = 1;
    message.msg_control = options.data();
    message.msg_controllen = options.size();
    const auto count = recvmsg(socket(), &message, MSG_DONTWAIT | MSG_TRUNC);
    if (count <= 0 || static_cast<std::size_t>(count) > buffer.size()) return;
    const std::string_view input(buffer.data(), count);
    if (input != presence::deviceProbe &&
        (!input.starts_with(presence::versionHello) || ntohs(sender.sin_port) != fw3::transfer::port)) return;
    unsigned interface{};
    for (auto* it = CMSG_FIRSTHDR(&message); it; it = CMSG_NXTHDR(&message, it)) {
        if (it->cmsg_level != IPPROTO_IP || it->cmsg_type != IP_PKTINFO || it->cmsg_len < CMSG_LEN(sizeof(in_pktinfo)))
            continue;
        in_pktinfo info{};
        std::memcpy(&info, CMSG_DATA(it), sizeof(info));
        interface = info.ipi_ifindex;
    }
    const auto& s = *state_;
    const auto source = s.lan;
    if (!source.interface || source.interface != interface || sender.sin_addr.s_addr == source.ip.s_addr ||
        ((sender.sin_addr.s_addr ^ source.ip.s_addr) & source.mask.s_addr)) return;
    s.send(source, sender, s.packet(presence::versionReply));
}

} // namespace fw3::transfer::linux_host
