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
import android.os.SystemClock;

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
    private static final int FIRST_SCAN_DELAY_MS = 4000;
    private static final int MAX_SCAN_DELAY_MS = 30000;
    private static final int FAILED_PEER_DELAY_MS = 30000;
    private final Context context;
    private final WifiP2pManager manager;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final String fallbackName, preferred;
    record Route(String key, InetAddress address, String interfaceName) {}
    private record Attempt(String key, String address, String name) {}

    private final Consumer<Route> route;
    private final Consumer<Set<String>> availability;
    private final Consumer<String> status;
    private final Runnable scan = this::discover;
    private final Runnable expire = this::connectionExpired;
    private final Runnable checkConnection = this::updateConnection;
    private WifiP2pManager.Channel channel;
    private Attempt attempt, checking;
    private Route connected;
    private Map<String, String> knownNames = Map.of();
    private final Map<String, Long> retryAfter = new HashMap<>();
    private Set<String> available = Set.of();
    private int scanDelay = FIRST_SCAN_DELAY_MS, discoveryGeneration;
    private boolean registered, foreground, closed, discovering, discoveryOpen, readingPeers;
    private final BroadcastReceiver events = new BroadcastReceiver() {
        @Override public void onReceive(Context ignored, Intent event) {
            if (closed || channel == null) return;
            if (WifiP2pManager.WIFI_P2P_PEERS_CHANGED_ACTION.equals(event.getAction()) && foreground)
                requestPeers();
            else if (WifiP2pManager.WIFI_P2P_CONNECTION_CHANGED_ACTION.equals(event.getAction()))
                updateConnection();
        }
    };

    WifiDirectLink(Context context, String fallbackName, String preferred,
                   Consumer<Route> route, Consumer<Set<String>> availability, Consumer<String> status) {
        this.context = context;
        this.fallbackName = fallbackName;
        this.preferred = preferred;
        this.route = route;
        this.availability = availability;
        this.status = status;
        manager = context.getSystemService(WifiP2pManager.class);
    }

    void setNames(Map<String, String> names) {
        if (!preferred.isEmpty() && !fallbackName.isEmpty() && !names.containsKey(preferred)) {
            names = new HashMap<>(names);
            names.put(preferred, fallbackName);
        }
        if (names.equals(knownNames)) return;
        final var previous = knownNames;
        knownNames = Map.copyOf(names);
        retryAfter.keySet().removeIf(key -> !java.util.Objects.equals(previous.get(key), knownNames.get(key)));
        if (attempt != null && !java.util.Objects.equals(previous.get(attempt.key()), knownNames.get(attempt.key()))) {
            cancelConnection();
            clearConnection();
        }
        scanDelay = FIRST_SCAN_DELAY_MS;
        if (knownNames.isEmpty()) {
            main.removeCallbacks(scan);
            publishAvailability(Set.of());
        }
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
                again();
            });
            if (channel == null) { again(); return; }
            if (!registered) {
                var filter = new IntentFilter(WifiP2pManager.WIFI_P2P_PEERS_CHANGED_ACTION);
                filter.addAction(WifiP2pManager.WIFI_P2P_CONNECTION_CHANGED_ACTION);
                if (Build.VERSION.SDK_INT >= 33) context.registerReceiver(events, filter, Context.RECEIVER_NOT_EXPORTED);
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
        main.removeCallbacks(scan);
        publishAvailability(connected == null ? Set.of() : Set.of(connected.key()));
    }

    private void resetDiscovery() {
        ++discoveryGeneration;
        discovering = discoveryOpen = readingPeers = false;
    }

    private void publishAvailability(Set<String> keys) {
        if (keys.equals(available)) return;
        available = Set.copyOf(keys);
        availability.accept(available);
    }

    private void again() {
        if (!canDiscover() || main.hasCallbacks(scan)) return;
        main.postDelayed(scan, scanDelay);
        scanDelay = Math.min(MAX_SCAN_DELAY_MS, scanDelay * 2);
    }

    private boolean canDiscover() {
        return foreground && !closed && attempt == null && !knownNames.isEmpty();
    }

    private void discover() {
        if (!canDiscover() || discovering || readingPeers) return;
        main.removeCallbacks(scan);
        if (channel == null) { resume(); return; }
        var currentChannel = channel;
        int generation = discoveryGeneration;
        discovering = true;
        discoveryOpen = false;
        try {
            manager.requestConnectionInfo(currentChannel, info -> {
                if (generation != discoveryGeneration) return;
                if (!canDiscover() || info.groupFormed) { finishDiscovery(generation, false); return; }
                try {
                    manager.discoverPeers(currentChannel, new WifiP2pManager.ActionListener() {
                        @Override public void onSuccess() { finishDiscovery(generation, true); }
                        @Override public void onFailure(int reason) { finishDiscovery(generation, false); }
                    });
                } catch (SecurityException denied) { searchDenied(generation); }
            });
        } catch (SecurityException denied) {
            searchDenied(generation);
        }
    }

    private void searchDenied(int generation) {
        if (generation != discoveryGeneration) return;
        discovering = discoveryOpen = readingPeers = false;
        publishAvailability(Set.of());
        status.accept("Wi-Fi Direct 검색 권한을 확인하세요.");
    }

    private void finishDiscovery(int generation, boolean started) {
        if (generation != discoveryGeneration) return;
        discovering = false;
        discoveryOpen = started;
        if (started) requestPeers();
        else again();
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
                var candidates = new java.util.TreeMap<String, WifiP2pDevice>();
                var nameCounts = new HashMap<String, Integer>();
                knownNames.values().forEach(name -> nameCounts.merge(name.toLowerCase(Locale.ROOT), 1, Integer::sum));
                knownNames.forEach((key, name) -> {
                    String lookup = name.toLowerCase(Locale.ROOT);
                    if (!duplicate.contains(lookup) && nameCounts.get(lookup) == 1 && radioNames.containsKey(lookup))
                        candidates.put(key, radioNames.get(lookup));
                });
                publishAvailability(candidates.keySet());
                long now = SystemClock.elapsedRealtime();
                candidates.keySet().removeIf(key -> retryAfter.getOrDefault(key, 0L) > now);
                if (candidates.isEmpty()) { again(); return; }
                String key = candidates.containsKey(preferred) ? preferred : candidates.firstKey();
                connect(key, candidates.get(key));
            });
        } catch (SecurityException denied) { searchDenied(generation); }
    }

    private void connect(String key, WifiP2pDevice target) {
        String address = target.deviceAddress;
        var config = new WifiP2pConfig();
        config.deviceAddress = address;
        config.groupOwnerIntent = 0;
        config.wps.setup = WpsInfo.PBC;
        resetDiscovery();
        main.removeCallbacks(scan);
        var pending = new Attempt(key, address, target.deviceName);
        attempt = pending;
        status.accept(pending.name() + "에 Wi-Fi Direct로 연결하는 중…");
        try {
            manager.connect(channel, config, new WifiP2pManager.ActionListener() {
                @Override public void onSuccess() { if (attempt == pending) updateConnection(); }
                @Override public void onFailure(int reason) {
                    if (attempt == pending) failConnection();
                }
            });
            main.postDelayed(expire, 45000);
            main.postDelayed(checkConnection, 2000);
        } catch (SecurityException denied) {
            clearConnection();
            status.accept("Wi-Fi Direct 연결 권한을 확인하세요.");
        }
    }

    private void updateConnection() {
        if (closed || channel == null || attempt == null || checking != null) return;
        main.removeCallbacks(checkConnection);
        var pending = attempt;
        checking = pending;
        try {
            manager.requestConnectionInfo(channel, info -> {
                if (attempt != pending) return;
                if (!info.groupFormed || info.isGroupOwner || !(info.groupOwnerAddress instanceof Inet4Address)) {
                    checking = null;
                    if (connected != null) failConnection();
                    else main.postDelayed(checkConnection, 2000);
                    return;
                }
                try {
                    manager.requestGroupInfo(channel, group -> {
                        if (attempt != pending) return;
                        checking = null;
                        if (group == null || group.getOwner() == null ||
                            !pending.address().equalsIgnoreCase(group.getOwner().deviceAddress)) {
                            if (connected != null) failConnection();
                            else main.postDelayed(checkConnection, 2000);
                            return;
                        }
                        main.removeCallbacks(expire);
                        var current = new Route(pending.key(), info.groupOwnerAddress, group.getInterface());
                        if (!current.equals(connected)) {
                            connected = current;
                            route.accept(current);
                            status.accept(pending.name() + " Wi-Fi Direct 연결됨");
                        }
                        publishAvailability(Set.of(pending.key()));
                        retryAfter.remove(pending.key());
                        scanDelay = FIRST_SCAN_DELAY_MS;
                    });
                } catch (SecurityException denied) { connectionDenied(); }
            });
        } catch (SecurityException denied) { connectionDenied(); }
    }

    private void clearConnection() {
        main.removeCallbacks(expire);
        main.removeCallbacks(checkConnection);
        attempt = checking = null;
        if (connected != null) {
            connected = null;
            route.accept(null);
        }
        publishAvailability(Set.of());
    }

    private void cancelConnection() {
        if (channel == null || attempt == null) return;
        try {
            if (connected != null) manager.removeGroup(channel, null);
            else manager.cancelConnect(channel, null);
        } catch (SecurityException ignored) {}
    }

    private void connectionDenied() {
        clearConnection();
        status.accept("Wi-Fi Direct 연결 권한을 확인하세요.");
    }

    private void failConnection() {
        if (attempt != null) retryAfter.put(attempt.key(), SystemClock.elapsedRealtime() + FAILED_PEER_DELAY_MS);
        clearConnection();
        scanDelay = FIRST_SCAN_DELAY_MS;
        again();
    }

    private void connectionExpired() {
        cancelConnection();
        failConnection();
        status.accept("Wi-Fi Direct 연결 시간이 초과되었습니다. 기존 네트워크를 사용합니다.");
    }

    @Override public void close() {
        closed = true;
        pause();
        if (registered) context.unregisterReceiver(events);
        if (channel != null) {
            cancelConnection();
            channel.close();
        }
        clearConnection();
    }
}
