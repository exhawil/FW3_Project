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
import java.util.HashSet;
import java.util.HashMap;
import java.util.Map;
import java.util.Locale;
import java.util.Set;
import java.util.function.Consumer;

/** Foreground bridge to Android's Wi-Fi P2P discovery and connection APIs. */
final class WifiDirectLink implements AutoCloseable {
    private final Context context;
    private final WifiP2pManager manager;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final String fallbackName, preferred;
    record Route(String key, InetAddress address, String interfaceName) {}

    private final Consumer<Route> route;
    private final Consumer<Set<String>> availability;
    private final Consumer<String> status;
    private final Runnable scan = this::discover;
    private final Runnable expire = this::connectionExpired;
    private WifiP2pManager.Channel channel;
    private String candidate;
    private String candidateKey, candidateName;
    private Map<String, String> knownNames = Map.of();
    private boolean registered, foreground, connected, closed;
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
        knownNames = Map.copyOf(names);
        if (candidateKey != null && !knownNames.containsKey(candidateKey)) {
            if (channel != null) {
                if (connected) manager.removeGroup(channel, null);
                else manager.cancelConnect(channel, null);
            }
            clearConnection();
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
        main.removeCallbacks(scan);
        availability.accept(connected ? Set.of(candidateKey) : Set.of());
    }

    private void again() {
        main.removeCallbacks(scan);
        if (foreground && !closed && candidate == null && !connected && !knownNames.isEmpty()) main.postDelayed(scan, 8000);
    }

    private void discover() {
        if (!foreground || closed || candidate != null || connected || knownNames.isEmpty()) return;
        main.removeCallbacks(scan);
        if (channel == null) { resume(); return; }
        try {
            manager.requestConnectionInfo(channel, info -> {
                if (closed || !foreground || channel == null || candidate != null) return;
                if (info.groupFormed) { again(); return; }
                try {
                    manager.discoverPeers(channel, new WifiP2pManager.ActionListener() {
                        @Override public void onSuccess() { requestPeers(); }
                        @Override public void onFailure(int reason) { again(); }
                    });
                } catch (SecurityException denied) { status.accept("Wi-Fi Direct 검색 권한을 확인하세요."); }
            });
        } catch (SecurityException denied) {
            status.accept("Wi-Fi Direct 검색 권한을 확인하세요.");
        }
    }

    private void requestPeers() {
        if (!foreground || closed || channel == null || candidate != null || connected) return;
        try {
            manager.requestPeers(channel, list -> {
                if (!foreground || closed || channel == null || candidate != null || connected) return;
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
                availability.accept(Set.copyOf(candidates.keySet()));
                if (candidates.isEmpty()) { again(); return; }
                String key = candidates.containsKey(preferred) ? preferred : candidates.firstKey();
                connect(key, candidates.get(key));
            });
        } catch (SecurityException denied) { status.accept("Wi-Fi Direct 검색 권한을 확인하세요."); }
    }

    private void connect(String key, WifiP2pDevice target) {
        String address = target.deviceAddress;
        var config = new WifiP2pConfig();
        config.deviceAddress = address;
        config.groupOwnerIntent = 0;
        config.wps.setup = WpsInfo.PBC;
        candidate = address;
        candidateKey = key;
        candidateName = target.deviceName;
        status.accept(candidateName + "에 Wi-Fi Direct로 연결하는 중…");
        try {
            manager.connect(channel, config, new WifiP2pManager.ActionListener() {
                @Override public void onSuccess() { updateConnection(); }
                @Override public void onFailure(int reason) {
                    if (closed || !address.equals(candidate)) return;
                    clearConnection();
                    again();
                }
            });
            main.postDelayed(expire, 45000);
        } catch (SecurityException denied) {
            clearConnection();
            status.accept("Wi-Fi Direct 연결 권한을 확인하세요.");
        }
    }

    private void updateConnection() {
        if (closed || channel == null || candidate == null) return;
        final String expected = candidate;
        try {
            manager.requestConnectionInfo(channel, info -> {
                if (closed || channel == null || !expected.equals(candidate)) return;
                if (!info.groupFormed || info.isGroupOwner || !(info.groupOwnerAddress instanceof Inet4Address)) {
                    if (connected) {
                        clearConnection();
                        again();
                    }
                    return;
                }
                manager.requestGroupInfo(channel, group -> {
                    if (closed || !expected.equals(candidate) || group == null || group.getOwner() == null ||
                        !expected.equalsIgnoreCase(group.getOwner().deviceAddress)) return;
                    main.removeCallbacks(expire);
                    boolean first = !connected;
                    connected = true;
                    route.accept(new Route(candidateKey, info.groupOwnerAddress, group.getInterface()));
                    availability.accept(Set.of(candidateKey));
                    if (first) status.accept(candidateName + " Wi-Fi Direct 연결됨");
                });
            });
        } catch (SecurityException denied) {
            clearConnection();
            status.accept("Wi-Fi Direct 연결 권한을 확인하세요.");
        }
    }

    private void clearConnection() {
        main.removeCallbacks(expire);
        candidate = null;
        candidateKey = null;
        candidateName = null;
        if (connected) route.accept(null);
        connected = false;
        availability.accept(Set.of());
    }

    private void connectionExpired() {
        if (channel != null && candidate != null && !connected) manager.cancelConnect(channel, null);
        clearConnection();
        status.accept("Wi-Fi Direct 연결 시간이 초과되었습니다. 기존 네트워크를 사용합니다.");
        again();
    }

    @Override public void close() {
        closed = true;
        pause();
        if (registered) context.unregisterReceiver(events);
        if (channel != null) {
            if (connected) manager.removeGroup(channel, null);
            else if (candidate != null) manager.cancelConnect(channel, null);
            channel.close();
        }
        clearConnection();
    }
}
