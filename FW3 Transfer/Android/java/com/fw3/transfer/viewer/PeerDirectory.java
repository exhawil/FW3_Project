package com.fw3.transfer.viewer;

import android.content.SharedPreferences;
import android.net.ConnectivityManager;
import android.net.LinkAddress;
import android.net.LinkProperties;
import android.net.Network;
import android.os.SystemClock;
import org.json.JSONObject;

import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.NetworkInterface;
import java.net.Socket;
import java.net.StandardSocketOptions;
import java.nio.ByteBuffer;
import java.nio.channels.DatagramChannel;
import java.nio.channels.SelectionKey;
import java.nio.channels.Selector;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.Set;
import java.util.stream.Collectors;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;

final class PeerDirectory implements AutoCloseable {
    static final int PORT = 47639;
    private static final String QUERY = "FW3Transfer/3?";
    private static final String HELLO = "FW3Transfer/3+", REPLY = "FW3Transfer/3=", BYE = "FW3Transfer/3-";
    static final String DEFAULT_NAME = "FW3 Android";
    private static final String ANDROID_SUFFIX = "\u2063";
    private static final int KEY_OFFSET = QUERY.length() + 16;
    private static final int NAME_OFFSET = KEY_OFFSET + 64;
    private final SharedPreferences settings;
    private final ConnectivityManager connectivity;
    private final Runnable changed, routeChanged;
    private final Map<String, LanPeer> nearby = new ConcurrentHashMap<>();
    private final byte[] nonce, bye;
    private volatile Announcement announcement;
    private final String ownKey;
    private volatile DatagramChannel socket;
    private volatile Selector selector;
    private volatile boolean closed;
    private final AtomicBoolean refreshRequested = new AtomicBoolean(true);
    private final AtomicBoolean networkChanged = new AtomicBoolean(true);
    private final AtomicReference<NetworkPath> defaultPath = new AtomicReference<>();
    private final ConnectivityManager.NetworkCallback networkEvents = new ConnectivityManager.NetworkCallback() {
        @Override public void onLinkPropertiesChanged(Network network, LinkProperties link) {
            var next = new NetworkPath(network, new HashSet<>(link.getLinkAddresses()));
            if (!next.equals(defaultPath.getAndSet(next))) onNetworkPathChanged();
        }
        @Override public void onLost(Network network) {
            var previous = defaultPath.get();
            if (previous != null && network.equals(previous.network()) && defaultPath.compareAndSet(previous, null))
                onNetworkPathChanged();
        }
    };
    private boolean watchingNetworks;
    private RelayRoute relayRoute;
    private RelayPresence relayPresence;
    private final Map<String, Boolean> relayStates = new ConcurrentHashMap<>();

    private record Announcement(byte[] hello, byte[] reply) {}
    private record LanPeer(Device device, String session) {}
    private record Subnet(InetAddress local, InetAddress broadcast) {}
    private record NetworkPath(Network network, Set<LinkAddress> addresses) {}

    record Device(String key, String name, String address, long seen, boolean android) {
        Device(String key, String name, String address, long seen) {
            this(key, name, address, seen, DEFAULT_NAME.equals(name));
        }
        boolean online() { return seen != 0; }
    }

    PeerDirectory(SharedPreferences settings, ConnectivityManager connectivity, String ownKey, String name,
                  Runnable changed, Runnable routeChanged) {
        this.settings = settings;
        this.connectivity = connectivity;
        this.changed = changed;
        this.routeChanged = routeChanged;
        this.ownKey = ownKey;
        nonce = Transport.nonce();
        setName(name);
        bye = packet(BYE, nonce, ownKey);
    }

    void setName(String name) {
        String label = DEFAULT_NAME.equals(name) ? name : name + ANDROID_SUFFIX;
        announcement = new Announcement(packet(HELLO, nonce, ownKey + label), packet(REPLY, nonce, ownKey + label));
        refresh();
    }

    private static byte[] packet(String magic, byte[] nonce, String body) {
        byte[] payload = body.getBytes(StandardCharsets.UTF_8);
        return ByteBuffer.allocate(magic.length() + nonce.length + payload.length)
            .put(magic.getBytes(StandardCharsets.US_ASCII)).put(nonce).put(payload).array();
    }

    static boolean keyValid(String key) { return key != null && key.matches("[0-9a-f]{64}"); }

    boolean paired(String key) { return keyValid(key) && settings.contains("peer." + key); }
    boolean automatic(String key) { return paired(key) && settings.getBoolean("auto." + key, false); }

    void remember(Device peer) throws Exception {
        if (!keyValid(peer.key())) throw new IllegalArgumentException("기기 키를 확인하세요.");
        Transport.lanAddress(peer.address());
        settings.edit().putString("peer." + peer.key(), new JSONObject()
            .put("name", peer.name()).put("address", peer.address()).put("android", peer.android()).toString()).apply();
        changed.run();
    }

    boolean relayPeer(String key) {
        if (!paired(key)) return false;
        if (settings.getBoolean("relay." + key, false)) return true;
        try {
            return new JSONObject(settings.getString("peer." + key, "")).optString("address").equals("relay");
        } catch (Exception ignored) { return false; }
    }

    Boolean relayOnline(String key) { return relayStates.get(key); }

    synchronized void setRelayRoute(RelayRoute route) {
        relayRoute = route;
        updateRelayPresence();
    }

    synchronized void reconnectRelay() {
        if (relayPresence != null) replaceRelayPresence(relayPresence.contacts);
    }

    private synchronized void updateRelayPresence() {
        var contacts = settings.getAll().keySet().stream().filter(key -> key.startsWith("peer."))
            .map(key -> key.substring(5)).filter(key -> !key.equals(ownKey) && !key.chars().allMatch(ch -> ch == '0')
                && relayPeer(key)).sorted().limit(64).collect(Collectors.toSet());
        if (relayPresence != null && relayRoute == relayPresence.route && contacts.equals(relayPresence.contacts))
            return;
        replaceRelayPresence(contacts);
    }

    private void replaceRelayPresence(Set<String> contacts) {
        if (relayPresence != null) relayPresence.stop();
        relayPresence = null;
        if (!relayStates.isEmpty()) {
            relayStates.clear();
            changed.run();
        }
        if (closed || relayRoute == null || contacts.isEmpty()) return;
        relayPresence = new RelayPresence(relayRoute, contacts);
        relayPresence.thread.start();
    }

    private final class RelayPresence {
        final RelayRoute route;
        final Set<String> contacts;
        final Thread thread = new Thread(this::watch, "FW3 relay presence");
        Socket current;

        RelayPresence(RelayRoute route, Set<String> contacts) {
            this.route = route;
            this.contacts = contacts;
        }

        void stop() {
            thread.interrupt();
            if (current != null) try { current.close(); } catch (java.io.IOException ignored) {}
        }

        void watch() {
            long retry = 1000;
            while (!Thread.currentThread().isInterrupted()) {
                long started = SystemClock.elapsedRealtime();
                try (var socket = route.connectLobby(5000, candidate -> {
                    synchronized (PeerDirectory.this) {
                        if (relayPresence != this || closed) throw new java.io.IOException("연결을 닫았습니다.");
                        current = candidate;
                    }
                })) {
                    route.watchPresence(socket, ownKey, contacts, (id, online) -> {
                        synchronized (PeerDirectory.this) {
                            if (relayPresence == this && !closed &&
                                !Boolean.valueOf(online).equals(relayStates.put(id, online))) changed.run();
                        }
                    });
                } catch (Exception ignored) {
                    // A missing or older relay can be retried without affecting LAN or transfers.
                } finally {
                    synchronized (PeerDirectory.this) {
                        current = null;
                        if (relayPresence == this && !relayStates.isEmpty()) {
                            relayStates.clear();
                            changed.run();
                        }
                    }
                }
                if (SystemClock.elapsedRealtime() - started >= 30_000) retry = 1000;
                try { Thread.sleep(retry); }
                catch (InterruptedException cancelled) { return; }
                retry = Math.min(retry * 2, 30_000);
            }
        }
    }

    void rememberRelay(String key, String name, Boolean android) throws Exception {
        if (!keyValid(key) || key.equals(ownKey) || key.chars().allMatch(ch -> ch == '0'))
            throw new IllegalArgumentException("상대 기기에서 확인한 기기 키를 입력하세요.");
        if (name.length() > 47 || name.codePoints().allMatch(Character::isWhitespace) ||
                name.codePoints().anyMatch(Character::isISOControl))
            throw new IllegalArgumentException("기기에 표시할 이름을 확인하세요.");
        var known = device(key);
        settings.edit().putString("peer." + key, new JSONObject()
            .put("name", name).put("address", known == null ? "relay" : known.address())
            .put("android", android != null ? android : known != null && known.android()).toString())
            .putBoolean("relay." + key, true).apply();
        updateRelayPresence();
        changed.run();
    }

    void automatic(String key, boolean enabled) {
        if (paired(key)) settings.edit().putBoolean("auto." + key, enabled).apply();
        changed.run();
    }

    void forget(String key) {
        settings.edit().remove("peer." + key).remove("auto." + key).remove("relay." + key).apply();
        updateRelayPresence();
        changed.run();
    }

    Device device(String key) {
        if (!keyValid(key)) return null;
        LanPeer entry = nearby.get(key);
        Device live = entry == null ? null : entry.device();
        String value = settings.getString("peer." + key, "");
        if (live != null && live.online() && !relayPeer(key)) return live;
        if (value.isEmpty()) return null;
        try {
            var saved = new JSONObject(value);
            String name = saved.getString("name");
            if (live != null && live.online()) return new Device(key, name, live.address(), live.seen(), live.android());
            return new Device(key, name, saved.getString("address"), 0, saved.optBoolean("android", DEFAULT_NAME.equals(name)));
        } catch (Exception ignored) { return null; }
    }

    List<Device> devices() {
        var result = new LinkedHashMap<String, Device>();
        for (String key : settings.getAll().keySet()) {
            if (!key.startsWith("peer.")) continue;
            Device peer = device(key.substring(5));
            if (peer != null) result.put(peer.key(), peer);
        }
        for (LanPeer entry : nearby.values()) {
            Device peer = entry.device();
            result.putIfAbsent(peer.key(), peer);
        }
        var ordered = new ArrayList<>(result.values());
        var external = new LinkedHashMap<>(relayStates);
        ordered.sort(Comparator.comparing((Device peer) -> peer.online() ||
            Boolean.TRUE.equals(external.get(peer.key()))).reversed()
            .thenComparing(p -> automatic(p.key()) ? 0 : 1).thenComparing(Device::name));
        return ordered;
    }

    void connectionFailed(String key, InetAddress address, long started) {
        if (key == null) return;
        var entry = nearby.get(key);
        if (entry != null && entry.device().address().equals(address.getHostAddress()) &&
            entry.device().seen() <= started && nearby.remove(key, entry)) changed.run();
    }

    private void wake() {
        var active = selector;
        if (active != null) active.wakeup();
    }

    void refresh() {
        refreshRequested.set(true);
        wake();
    }

    private void onNetworkPathChanged() {
        networkChanged.set(true);
        wake();
        routeChanged.run();
    }

    synchronized void start() {
        if (connectivity != null) {
            try {
                Network network = connectivity.getActiveNetwork();
                LinkProperties link = network == null ? null : connectivity.getLinkProperties(network);
                if (link != null) defaultPath.set(new NetworkPath(network, new HashSet<>(link.getLinkAddresses())));
                connectivity.registerDefaultNetworkCallback(networkEvents);
                watchingNetworks = true;
            } catch (RuntimeException unavailable) {
                android.util.Log.w("FW3Peers", "Network change notifications are unavailable", unavailable);
            }
        }
        new Thread(this::discover, "FW3 nearby devices").start();
    }

    private void discover() {
        try (var udp = DatagramChannel.open(); var events = Selector.open()) {
            udp.setOption(StandardSocketOptions.SO_BROADCAST, true);
            udp.bind(new InetSocketAddress(PORT));
            udp.configureBlocking(false);
            udp.register(events, SelectionKey.OP_READ);
            socket = udp;
            selector = events;
            var buffer = ByteBuffer.allocate(512);
            Set<Subnet> subnets = Set.of();
            NetworkPath lastPath = defaultPath.get();
            try {
                while (!closed) {
                    boolean announce = refreshRequested.getAndSet(false);
                    if (networkChanged.getAndSet(false)) {
                        var current = subnets();
                        var path = defaultPath.get();
                        if (!current.equals(subnets) || !Objects.equals(path, lastPath)) {
                            if (!nearby.isEmpty()) {
                                nearby.clear();
                                changed.run();
                            }
                            subnets = current;
                            lastPath = path;
                            announce = true;
                        }
                    }
                    if (announce) broadcast(udp, subnets, announcement.hello(), true);
                    events.select();
                    if (closed || events.selectedKeys().isEmpty()) continue;
                    events.selectedKeys().clear();
                    buffer.clear();
                    if (!(udp.receive(buffer) instanceof InetSocketAddress sender)) continue;
                    try { handle(udp, sender, buffer.array(), buffer.position()); }
                    catch (Exception invalid) { /* Ignore malformed or unreachable peers. */ }
                }
            } finally { broadcast(udp, subnets, bye, false); }
        } catch (Exception problem) {
            if (!closed) android.util.Log.w("FW3Peers", "Nearby discovery is unavailable", problem);
        } finally {
            selector = null;
            socket = null;
        }
    }

    private static Set<Subnet> subnets() {
        var result = new HashSet<Subnet>();
        try {
            for (var adapter : java.util.Collections.list(NetworkInterface.getNetworkInterfaces())) {
                if (!adapter.isUp() || adapter.isLoopback()) continue;
                for (var network : adapter.getInterfaceAddresses()) {
                    InetAddress address = network.getBroadcast();
                    InetAddress local = network.getAddress();
                    if (address != null && (local.isSiteLocalAddress() || local.isLinkLocalAddress()))
                        result.add(new Subnet(local, address));
                }
            }
        } catch (Exception ignored) {}
        return result;
    }

    private void broadcast(DatagramChannel udp, Set<Subnet> subnets, byte[] presence, boolean probe) {
        byte[] query = QUERY.getBytes(StandardCharsets.US_ASCII);
        for (var subnet : subnets) {
            try {
                send(udp, presence, subnet.broadcast(), PORT);
                if (probe) send(udp, query, subnet.broadcast(), PORT);
            } catch (Exception ignored) {}
        }
        for (Device peer : devices()) {
            try {
                InetAddress address = Transport.lanAddress(peer.address());
                send(udp, presence, address, PORT);
                if (probe && paired(peer.key())) send(udp, query, address, PORT);
            }
            catch (Exception ignored) {}
        }
    }

    private void handle(DatagramChannel udp, InetSocketAddress sender, byte[] data, int size) throws Exception {
        InetAddress address = sender.getAddress();
        if (!(address instanceof Inet4Address) || (!address.isSiteLocalAddress() && !address.isLinkLocalAddress()))
            return;
        if (size < QUERY.length()) return;
        String command = new String(data, 0, QUERY.length(), StandardCharsets.US_ASCII);
        if (command.equals(QUERY) && size == QUERY.length()) {
            send(udp, announcement.reply(), address, sender.getPort());
            return;
        }
        if (size < NAME_OFFSET || (!command.equals(HELLO) && !command.equals(REPLY) && !command.equals(BYE))) return;
        String key = new String(data, KEY_OFFSET, 64, StandardCharsets.US_ASCII);
        if (!keyValid(key) || ownKey.equals(key)) return;
        String session = new String(data, QUERY.length(), KEY_OFFSET - QUERY.length(), StandardCharsets.ISO_8859_1);
        if (command.equals(BYE)) {
            var live = nearby.get(key);
            if (size == NAME_OFFSET && live != null && session.equals(live.session()) &&
                address.getHostAddress().equals(live.device().address()) && nearby.remove(key, live))
                changed.run();
            return;
        }
        String name = StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(data, NAME_OFFSET, size - NAME_OFFSET)).toString();
        boolean android = name.endsWith(ANDROID_SUFFIX) || DEFAULT_NAME.equals(name);
        if (name.endsWith(ANDROID_SUFFIX)) name = name.substring(0, name.length() - ANDROID_SUFFIX.length());
        if (name.length() > 48 || name.codePoints().allMatch(Character::isWhitespace) ||
                name.codePoints().anyMatch(Character::isISOControl)) return;
        if (nearby.size() >= 64 && !nearby.containsKey(key) && !paired(key)) return;
        var current = new Device(key, name, address.getHostAddress(), SystemClock.elapsedRealtimeNanos(), android);
        var old = nearby.put(key, new LanPeer(current, session));
        if (old == null || !old.device().name().equals(name) || !old.device().address().equals(current.address()) ||
                old.device().android() != current.android())
            changed.run();
        if (command.equals(HELLO)) send(udp, announcement.reply(), address, sender.getPort());
    }

    private static void send(DatagramChannel socket, byte[] data, InetAddress address, int port) throws Exception {
        socket.send(ByteBuffer.wrap(data), new InetSocketAddress(address, port));
    }

    void announce(InetAddress peer) throws Exception {
        DatagramChannel udp = socket;
        if (udp == null) throw new java.io.IOException("기기 검색이 아직 준비되지 않았습니다.");
        send(udp, announcement.hello(), peer, PORT);
        send(udp, QUERY.getBytes(StandardCharsets.US_ASCII), peer, PORT);
    }

    @Override public synchronized void close() {
        closed = true;
        wake();
        if (watchingNetworks) {
            connectivity.unregisterNetworkCallback(networkEvents);
            watchingNetworks = false;
        }
        if (relayPresence != null) relayPresence.stop();
        relayPresence = null;
        relayStates.clear();
    }
}
