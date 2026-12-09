package com.fw3.transfer.viewer;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.net.wifi.WpsInfo;
import android.net.wifi.p2p.WifiP2pConfig;
import android.net.wifi.p2p.WifiP2pDevice;
import android.net.wifi.p2p.WifiP2pManager;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;

import java.net.Inet4Address;
import java.net.InetAddress;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Locale;
import java.util.Set;
import java.util.function.Consumer;

/** Foreground bridge to Android's Wi-Fi P2P discovery and connection APIs. */
final class WifiDirectLink implements AutoCloseable {
    private static final int CONNECTION_TIMEOUT_MS = 25000, DISCOVERY_TIMEOUT_MS = 12000;
    private static final String LOG = "FW3Direct";
    private final Context context;
    private final WifiP2pManager manager;
    private final Handler main = new Handler(Looper.getMainLooper());
    record Route(String key, InetAddress address, String interfaceName) {}
    private record Attempt(String key, String address, String name, boolean ownsGroup) {}

    private final Consumer<Route> route;
    private final Consumer<Set<String>> availability;
    private final Consumer<String> status;
    private final Runnable expire = this::connectionExpired;
    private WifiP2pManager.Channel channel;
    private Attempt attempt, checking;
    private boolean connectionChanged;
    private Route connected;
    private Map<String, String> knownNames = Map.of();
    private Map<String, WifiP2pDevice> candidates = Map.of();
    private Consumer<Route> completion;
    private String connectingKey;
    private final Runnable discoveryExpired = () -> {
        if (connectingKey != null) {
            android.util.Log.i(LOG, "Requested peer was not discovered");
            complete(null);
        }
    };
    private Set<String> available = Set.of();
    private int discoveryGeneration;
    private boolean registered, foreground, closed, discovering, discoveryOpen, readingPeers, peersChanged;
    private final BroadcastReceiver events = new BroadcastReceiver() {
        @Override public void onReceive(Context ignored, Intent event) {
            if (closed || channel == null) return;
            if (WifiP2pManager.WIFI_P2P_PEERS_CHANGED_ACTION.equals(event.getAction()) && foreground)
                peerListChanged();
            else if (WifiP2pManager.WIFI_P2P_CONNECTION_CHANGED_ACTION.equals(event.getAction()))
                connectionEvent();
        }
    };

    WifiDirectLink(Context context, Consumer<Route> route, Consumer<Set<String>> availability, Consumer<String> status) {
        this.context = context;
        this.route = route;
        this.availability = availability;
        this.status = status;
        manager = context.getSystemService(WifiP2pManager.class);
    }

    void setNames(Map<String, String> names) {
        if (names.equals(knownNames)) return;
        final var previous = knownNames;
        knownNames = Map.copyOf(names);
        var current = new HashMap<>(candidates);
        current.keySet().removeIf(key -> !java.util.Objects.equals(previous.get(key), knownNames.get(key)));
        setCandidates(current);
        if (attempt != null && !java.util.Objects.equals(previous.get(attempt.key()), knownNames.get(attempt.key()))) {
            cancelConnection();
            clearConnection();
        }
        if (connectingKey != null && !knownNames.containsKey(connectingKey)) complete(null);
        discover();
    }

    void resume() {
        foreground = true;
        if (closed) return;
        if (manager == null) {
            status.accept("이 기기에서 Wi-Fi Direct를 사용할 수 없습니다.");
            return;
        }
        try {
            if (channel == null) channel = manager.initialize(context, main.getLooper(), () -> {
                channel = null;
                resetDiscovery();
                clearConnection();
            });
            if (channel == null) return;
            if (!registered) {
                var filter = new IntentFilter(WifiP2pManager.WIFI_P2P_PEERS_CHANGED_ACTION);
                filter.addAction(WifiP2pManager.WIFI_P2P_CONNECTION_CHANGED_ACTION);
                if (Build.VERSION.SDK_INT >= 33) context.registerReceiver(events, filter, Context.RECEIVER_EXPORTED);
                else context.registerReceiver(events, filter);
                registered = true;
            }
            discover();
        } catch (SecurityException denied) {
            status.accept("Wi-Fi Direct 검색 권한을 확인하세요.");
        }
    }

    void pause() {
        foreground = false;
        resetDiscovery();
    }

    private void resetDiscovery() {
        ++discoveryGeneration;
        discovering = discoveryOpen = readingPeers = peersChanged = false;
    }

    private void publishAvailability(Set<String> keys) {
        if (keys.equals(available)) return;
        available = Set.copyOf(keys);
        availability.accept(available);
    }

    private void setCandidates(Map<String, WifiP2pDevice> peers) {
        candidates = Map.copyOf(peers);
        var keys = new HashSet<>(knownNames.keySet());
        if (connected != null) keys.add(connected.key());
        publishAvailability(keys);
    }

    boolean available(String key) { return available.contains(key); }

    void refresh() { discover(); }

    private void peerListChanged() {
        if (readingPeers) peersChanged = true;
        else requestPeers();
    }

    private boolean canDiscover() {
        return foreground && !closed && attempt == null && !knownNames.isEmpty();
    }

    private void discover() {
        if (!canDiscover() || discovering || readingPeers) return;
        if (channel == null) return;
        var currentChannel = channel;
        int generation = discoveryGeneration;
        discovering = true;
        discoveryOpen = false;
        try {
            manager.requestConnectionInfo(currentChannel, info -> {
                if (generation != discoveryGeneration) return;
                if (!canDiscover()) {
                    discovering = false;
                    return;
                }
                try {
                    if (info.groupFormed) {
                        useExistingGroup(currentChannel, generation, info);
                        return;
                    }
                    manager.discoverPeers(currentChannel, new WifiP2pManager.ActionListener() {
                        @Override public void onSuccess() { finishDiscovery(generation); }
                        @Override public void onFailure(int reason) {
                            android.util.Log.i(LOG, "Discovery request status: " + reason);
                            finishDiscovery(generation);
                        }
                    });
                } catch (SecurityException denied) { searchDenied(generation); }
            });
        } catch (SecurityException denied) {
            searchDenied(generation);
        }
    }

    private void useExistingGroup(WifiP2pManager.Channel current, int generation, android.net.wifi.p2p.WifiP2pInfo info) {
        if (connectingKey == null || info.isGroupOwner || !(info.groupOwnerAddress instanceof Inet4Address)) {
            discovering = false;
            return;
        }
        manager.requestGroupInfo(current, group -> {
            if (generation != discoveryGeneration) return;
            discovering = false;
            String key = connectingKey;
            if (key == null || group == null) return;
            var owner = group.getOwner();
            String name = knownNames.get(key);
            if (owner == null || name == null || owner.deviceAddress == null ||
                    !name.equalsIgnoreCase(owner.deviceName) ||
                    knownNames.values().stream().filter(name::equalsIgnoreCase).count() != 1) return;
            attempt = new Attempt(key, owner.deviceAddress, name, false);
            publishRoute(attempt, info.groupOwnerAddress, group.getInterface());
        });
    }

    private void searchDenied(int generation) {
        if (generation != discoveryGeneration) return;
        discovering = discoveryOpen = readingPeers = false;
        setCandidates(Map.of());
        status.accept("Wi-Fi Direct 검색 권한을 확인하세요.");
    }

    private void finishDiscovery(int generation) {
        if (generation != discoveryGeneration) return;
        discovering = false;
        // A scan already running for another app can still provide Android's peer list.
        discoveryOpen = true;
        requestPeers();
    }

    private void requestPeers() {
        if (!canDiscover() || channel == null || !discoveryOpen || readingPeers) return;
        int generation = discoveryGeneration;
        readingPeers = true;
        try {
            manager.requestPeers(channel, list -> {
                if (generation != discoveryGeneration) return;
                readingPeers = false;
                if (!canDiscover()) return;
                var radioNames = new HashMap<String, WifiP2pDevice>();
                var duplicate = new HashSet<String>();
                for (var peer : list.getDeviceList()) {
                    if (peer.status != WifiP2pDevice.AVAILABLE || peer.deviceName == null) continue;
                    String name = peer.deviceName.toLowerCase(Locale.ROOT);
                    if (radioNames.putIfAbsent(name, peer) != null) duplicate.add(name);
                }
                var detected = new HashMap<String, WifiP2pDevice>();
                var nameCounts = new HashMap<String, Integer>();
                knownNames.values().forEach(name -> nameCounts.merge(name.toLowerCase(Locale.ROOT), 1, Integer::sum));
                knownNames.forEach((key, name) -> {
                    String lookup = name.toLowerCase(Locale.ROOT);
                    if (!duplicate.contains(lookup) && nameCounts.get(lookup) == 1 && radioNames.containsKey(lookup))
                        detected.put(key, radioNames.get(lookup));
                });
                setCandidates(detected);
                var waiting = connectingKey;
                if (waiting != null)
                    android.util.Log.i(LOG, "Discovered " + list.getDeviceList().size() + " radio peer(s), matches: " + detected.size());
                var requested = waiting == null ? null : detected.get(waiting);
                if (requested != null) {
                    startConnection(waiting, requested);
                    return;
                }
                if (peersChanged) {
                    peersChanged = false;
                    requestPeers();
                }
            });
        } catch (SecurityException denied) { searchDenied(generation); }
    }

    void connect(String key, Consumer<Route> result) {
        if (connected != null && connected.key().equals(key)) { result.accept(connected); return; }
        if (closed || channel == null || !knownNames.containsKey(key) || completion != null) {
            result.accept(null);
            return;
        }
        completion = result;
        var target = candidates.get(key);
        if (target == null && connected != null) {
            complete(null);
        } else if (target == null) {
            connectingKey = key;
            main.postDelayed(discoveryExpired, DISCOVERY_TIMEOUT_MS);
            discover();
        } else startConnection(key, target);
    }

    private void startConnection(String key, WifiP2pDevice target) {
        main.removeCallbacks(discoveryExpired);
        connectingKey = null;
        resetDiscovery();
        var pending = new Attempt(key, target.deviceAddress, target.deviceName, true);
        boolean switching = connected != null;
        connected = null;
        attempt = pending;
        checking = null;
        if (switching) route.accept(null);
        main.postDelayed(expire, CONNECTION_TIMEOUT_MS);
        if (!switching) { join(pending); return; }
        try {
            manager.removeGroup(channel, new WifiP2pManager.ActionListener() {
                @Override public void onSuccess() { if (attempt == pending) join(pending); }
                @Override public void onFailure(int reason) { if (attempt == pending) failConnection(); }
            });
        } catch (SecurityException denied) { connectionDenied(); }
    }

    private void join(Attempt pending) {
        android.util.Log.i(LOG, "Starting P2P association");
        var config = new WifiP2pConfig();
        config.deviceAddress = pending.address();
        config.groupOwnerIntent = 0;
        config.wps.setup = WpsInfo.PBC;
        try {
            manager.connect(channel, config, new WifiP2pManager.ActionListener() {
                @Override public void onSuccess() { if (attempt == pending) updateConnection(); }
                @Override public void onFailure(int reason) {
                    if (attempt == pending) {
                        android.util.Log.i(LOG, "Association request status: " + reason);
                        failConnection();
                    }
                }
            });
        } catch (SecurityException denied) {
            clearConnection();
            status.accept("Wi-Fi Direct 연결 권한을 확인하세요.");
        }
    }

    private void connectionEvent() {
        if (checking != null) connectionChanged = true;
        else updateConnection();
    }

    private void finishConnectionCheck() {
        checking = null;
        if (connectionChanged) {
            connectionChanged = false;
            updateConnection();
        }
    }

    private void updateConnection() {
        if (closed || channel == null || attempt == null || checking != null) return;
        var pending = attempt;
        checking = pending;
        try {
            manager.requestConnectionInfo(channel, info -> {
                if (attempt != pending) return;
                if (!info.groupFormed || info.isGroupOwner || !(info.groupOwnerAddress instanceof Inet4Address)) {
                    if (connected != null) clearConnection();
                    else finishConnectionCheck();
                    return;
                }
                try {
                    manager.requestGroupInfo(channel, group -> {
                        if (attempt != pending) return;
                        if (group == null || group.getOwner() == null ||
                            !pending.address().equalsIgnoreCase(group.getOwner().deviceAddress)) {
                            if (connected != null) clearConnection();
                            else finishConnectionCheck();
                            return;
                        }
                        publishRoute(pending, info.groupOwnerAddress, group.getInterface());
                        finishConnectionCheck();
                    });
                } catch (SecurityException denied) { connectionDenied(); }
            });
        } catch (SecurityException denied) { connectionDenied(); }
    }

    private void publishRoute(Attempt pending, InetAddress address, String interfaceName) {
        main.removeCallbacks(expire);
        var current = new Route(pending.key(), address, interfaceName);
        if (!current.equals(connected)) {
            connected = current;
            route.accept(current);
            android.util.Log.i(LOG, "P2P group ready on " + current.interfaceName() + " to " + current.address().getHostAddress());
            status.accept(pending.name() + " Wi-Fi Direct 연결됨");
        }
        setCandidates(candidates);
        complete(current);
    }

    private void clearConnection() {
        main.removeCallbacks(expire);
        attempt = checking = null;
        connectionChanged = false;
        if (connected != null) {
            connected = null;
            route.accept(null);
        }
        setCandidates(candidates);
        complete(null);
    }

    private void complete(Route result) {
        main.removeCallbacks(discoveryExpired);
        connectingKey = null;
        var callback = completion;
        completion = null;
        if (callback != null) callback.accept(result);
    }

    private void cancelConnection() {
        if (channel == null || attempt == null || !attempt.ownsGroup()) return;
        try {
            if (connected != null) manager.removeGroup(channel, null);
            else manager.cancelConnect(channel, null);
        } catch (SecurityException ignored) {}
    }

    private void connectionDenied() {
        clearConnection();
        status.accept("Wi-Fi Direct 연결 권한을 확인하세요.");
    }

    private void failConnection() { clearConnection(); }

    private void connectionExpired() {
        android.util.Log.i(LOG, "P2P association timed out");
        cancelConnection();
        failConnection();
    }

    @Override public void close() {
        closed = true;
        pause();
        completion = null;
        if (registered) context.unregisterReceiver(events);
        if (channel != null) {
            cancelConnection();
            channel.close();
        }
        candidates = Map.of();
        clearConnection();
    }
}
