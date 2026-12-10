#include "transfer.hpp"

#include <algorithm>

namespace fw3::transfer {

bool PresenceSessions::retired(const Peer& peer) const {
    return !peer.session.empty() && std::ranges::any_of(retired_, [&](const auto& entry) {
        return entry.first == peer.deviceId && entry.second == peer.session;
    });
}

void PresenceSessions::retire(const Peer& peer) {
    if (peer.session.empty() || retired(peer)) return;
    constexpr size_t capacity = 256;
    retired_.emplace_back(peer.deviceId, peer.session);
    if (retired_.size() > capacity) retired_.pop_front();
}

bool same_peer(const Peer& first, const Peer& second) {
    return !first.deviceId.empty() && first.deviceId == second.deviceId;
}

PeerUpdate PresenceSessions::merge(std::vector<Peer>& peers, const Peer& event, std::wstring* selectedAddress) {
    if (event.deviceId.empty() || retired(event)) return {};
    if (event.departed) retire(event);
    auto existing = std::ranges::find(peers, event.deviceId, &Peer::deviceId);
    if (existing == peers.end()) {
        if (!event.online) return {};
        peers.push_back(event);
        return {true, true};
    }
    if (!event.online) {
        if (existing->session != event.session) return {};
        if (!existing->online) return {true, false};
        existing->online = false;
        return {true, true};
    }
    if (event.session == existing->session && event.presenceRevision < existing->presenceRevision) {
        if (!existing->online || !existing->wifiDirect || event.wifiDirect || event.address.starts_with(L"relay/"))
            return {};
        // An older LAN announcement can supply the fallback address without rolling back the peer metadata.
        if (selectedAddress && *selectedAddress == existing->address) *selectedAddress = event.address;
        existing->address = event.address;
        existing->wifiDirect = false;
        return {true, true};
    }
    const bool keepLan = !event.session.empty() && existing->online && event.session == existing->session &&
                         event.wifiDirect && !existing->wifiDirect &&
                         !existing->address.starts_with(L"relay/");
    const auto& address = keepLan ? existing->address : event.address;
    const bool wifiDirect = event.wifiDirect && !keepLan;
    if (existing->online && existing->name == event.name && existing->address == address &&
        existing->session == event.session && existing->android == event.android && existing->appVersion == event.appVersion &&
        existing->wifiDirect == wifiDirect && existing->hasApps == event.hasApps &&
        existing->linuxDevice == event.linuxDevice && existing->linuxLogin == event.linuxLogin) {
        existing->presenceRevision = event.presenceRevision;
        existing->departed = event.departed;
        return {true, false};
    }
    Peer updated = event;
    if (keepLan) updated.address = address;
    updated.wifiDirect = wifiDirect;
    if (existing->session != event.session) retire(*existing);
    if (selectedAddress && *selectedAddress == existing->address && *selectedAddress != address) *selectedAddress = address;
    *existing = std::move(updated);
    return {true, true};
}

}
