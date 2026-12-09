#include "transfer.hpp"

#include <algorithm>

namespace fw3::transfer {

bool same_peer(const Peer& first, const Peer& second) {
    return !first.deviceId.empty() && first.deviceId == second.deviceId;
}

bool merge_peer(std::vector<Peer>& peers, const Peer& event, std::wstring* selectedAddress) {
    if (event.deviceId.empty()) return false;
    auto existing = std::ranges::find(peers, event.deviceId, &Peer::deviceId);
    if (existing == peers.end()) {
        if (!event.online) return false;
        peers.push_back(event);
        return true;
    }
    if (!event.online) {
        if (!existing->online || existing->session != event.session) return false;
        existing->online = false;
        return true;
    }
    Peer updated = event;
    if (!event.session.empty() && event.session == existing->session && event.android && event.wifiDirect &&
        !existing->wifiDirect && !existing->address.starts_with(L"relay/")) {
        updated.address = existing->address;
        updated.wifiDirect = false;
    }
    if (selectedAddress && *selectedAddress == existing->address) *selectedAddress = updated.address;
    const bool changed = !existing->online || existing->name != updated.name || existing->address != updated.address ||
        existing->session != updated.session || existing->deviceId != updated.deviceId ||
        existing->android != updated.android || existing->appVersion != updated.appVersion || existing->wifiDirect != updated.wifiDirect ||
        existing->hasApps != updated.hasApps;
    *existing = std::move(updated);
    return changed;
}

}
