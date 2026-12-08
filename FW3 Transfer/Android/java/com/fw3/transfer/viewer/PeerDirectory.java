package com.fw3.transfer.viewer;

import android.content.SharedPreferences;
import android.net.ConnectivityManager;
import android.net.LinkAddress;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.NetworkRequest;
import android.os.SystemClock;
import org.json.JSONObject;

import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.NetworkInterface;
import java.net.Socket;
import java.net.StandardProtocolFamily;
import java.net.StandardSocketOptions;
import java.nio.ByteBuffer;
import java.nio.channels.DatagramChannel;
import java.nio.channels.SelectionKey;
import java.nio.channels.Selector;
import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Iterator;
import java.util.Map;
import java.util.Objects;
import java.util.Set;
import java.util.stream.Collectors;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;

final class PeerDirectory implements AutoCloseable {
    static final int PORT = 47639;
    private static final InetSocketAddress BROADCAST = new InetSocketAddress("255.255.255.255", PORT);
    private static final String QUERY = "FW3Transfer/3?";
    private static final byte[] QUERY_BYTES = QUERY.getBytes(StandardCharsets.US_ASCII);
    private static final String HELLO = "FW3Transfer/3+", REPLY = "FW3Transfer/3=", BYE = "FW3Transfer/3-";
    private static final String DIRECT_OFFER = "FW3Transfer/3W";
    static final String DEFAULT_NAME = "FW3 Android";
    private static final String ANDROID_SUFFIX = "\u2063";
    private static final int KEY_OFFSET = QUERY.length() + 16;
    private static final int NAME_OFFSET = KEY_OFFSET + 64;
    private final SharedPreferences settings;
    private final ConnectivityManager connectivity;
    private final Runnable changed, routeChanged;
    private final Map<String, LanPeer> nearby = new ConcurrentHashMap<>();
    private final Map<String, WifiOffer> wifiOffers = new ConcurrentHashMap<>();
    private final byte[] nonce, bye;
    private volatile Announcement announcement;
    private final String ownKey;
    private volatile DatagramChannel socket;
    private volatile Selector selector;
    private volatile boolean closed;
    private final AtomicBoolean refreshRequested = new AtomicBoolean(true);
    private final AtomicBoolean networkChanged = new AtomicBoolean(true);
    private final AtomicReference<NetworkPath> defaultPath = new AtomicReference<>();
    private final AtomicReference<DirectPeer> directPeer = new AtomicReference<>();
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
    private final ConnectivityManager.NetworkCallback lanEvents = new ConnectivityManager.NetworkCallback() {
        @Override public void onLinkPropertiesChanged(Network network, LinkProperties link) { refreshLanPaths(); }
        @Override public void onLost(Network network) { refreshLanPaths(); }
    };
    private boolean watchingNetworks;
    private boolean watchingLan;
    private RelayRoute relayRoute;
    private RelayPresence relayPresence;
    private final Map<String, Boolean> relayStates = new ConcurrentHashMap<>();

    private record Announcement(byte[] hello, byte[] reply) {}
    private record LanPeer(Device device, String session) {}
    private record WifiOffer(String session, long revision, String deviceName) {}
    private record DirectPeer(String key, InetAddress address, LanPeer live) {}
    private record Subnet(InetAddress local, InetAddress broadcast, int prefix) {}
    private record NetworkPath(Network network, Set<LinkAddress> addresses) {}
    private record LanPath(Network network, Subnet subnet) {}
    private record QueryTarget(DatagramChannel channel, InetAddress address) {}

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
        var direct = directPeer.get();
        if (direct != null && direct.live() != null && direct.key().equals(key) && paired(key))
            return direct.live().device();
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

    Map<String, String> wifiDirectNames() {
        var names = new java.util.TreeMap<String, String>();
        wifiOffers.forEach((key, offer) -> {
            if (paired(key) && !offer.deviceName().isEmpty()) names.put(key, offer.deviceName());
        });
        return names;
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

    void directRoute(String key, InetAddress address) {
        var current = directPeer.get();
        if (current != null && current.key().equals(key) && current.address().equals(address)) return;
        if (current == null && address == null) return;
        directPeer.set(address == null ? null : new DirectPeer(key, address, null));
        wake();
        changed.run();
    }

    private void onNetworkPathChanged() {
        networkChanged.set(true);
        wake();
        routeChanged.run();
    }

    private void refreshLanPaths() {
        networkChanged.set(true);
        wake();
    }

    synchronized void start() {
        if (connectivity != null) {
            try {
                Network network = connectivity.getActiveNetwork();
                LinkProperties link = network == null ? null : connectivity.getLinkProperties(network);
                if (link != null) defaultPath.set(new NetworkPath(network, new HashSet<>(link.getLinkAddresses())));
                connectivity.registerDefaultNetworkCallback(networkEvents);
                watchingNetworks = true;
                connectivity.registerNetworkCallback(new NetworkRequest.Builder()
                    .addTransportType(NetworkCapabilities.TRANSPORT_WIFI)
                    .addTransportType(NetworkCapabilities.TRANSPORT_ETHERNET).build(), lanEvents);
                watchingLan = true;
            } catch (RuntimeException unavailable) {
                android.util.Log.w("FW3Peers", "Network change notifications are unavailable", unavailable);
            }
        }
        new Thread(this::discover, "FW3 nearby devices").start();
    }

    private void discover() {
        try (var udp = DatagramChannel.open(StandardProtocolFamily.INET); var events = Selector.open()) {
            udp.setOption(StandardSocketOptions.SO_BROADCAST, true);
            udp.bind(new InetSocketAddress(InetAddress.getByAddress(new byte[4]), PORT));
            udp.configureBlocking(false);
            udp.register(events, SelectionKey.OP_READ);
            socket = udp;
            selector = events;
            var buffer = ByteBuffer.allocate(512);
            Set<Subnet> subnets = Set.of();
            var probes = new LinkedHashMap<LanPath, DatagramChannel>();
            var pendingQueries = new ArrayDeque<QueryTarget>();
            long started = 0, nextQuery = 0;
            long nextDirect = 0;
            InetAddress probedDirectAddress = null;
            String probedDirectKey = null;
            NetworkPath lastPath = defaultPath.get();
            try {
                while (!closed) {
                    boolean announce = refreshRequested.getAndSet(false);
                    if (networkChanged.getAndSet(false)) {
                        announce |= updateProbes(events, probes);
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
                    if (announce) {
                        broadcast(udp, subnets, announcement.hello(), true);
                        probes.forEach((path, probe) -> query(probe, path.subnet().broadcast()));
                        started = SystemClock.elapsedRealtimeNanos();
                        nextQuery = SystemClock.elapsedRealtime() + 500;
                        pendingQueries.clear();
                        nextDirect = 0;
                    }
                    var direct = directPeer.get();
                    if (direct == null) {
                        probedDirectAddress = null;
                        probedDirectKey = null;
                    } else if (!direct.address().equals(probedDirectAddress) || !direct.key().equals(probedDirectKey)) {
                        probedDirectAddress = direct.address();
                        probedDirectKey = direct.key();
                        nextDirect = 0;
                    }
                    if (direct != null && SystemClock.elapsedRealtime() >= nextDirect) {
                        if (direct.live() != null && SystemClock.elapsedRealtimeNanos() - direct.live().device().seen() >
                                java.util.concurrent.TimeUnit.SECONDS.toNanos(20) &&
                                directPeer.compareAndSet(direct, new DirectPeer(direct.key(), direct.address(), null)))
                            changed.run();
                        try { send(udp, announcement.hello(), direct.address(), PORT); }
                        catch (Exception unreachable) { /* The direct interface may have gone away. */ }
                        nextDirect = SystemClock.elapsedRealtime() + 5000;
                    }
                    if (nextQuery != 0 && SystemClock.elapsedRealtime() >= nextQuery) {
                        if (started != 0) {
                            final long since = started;
                            started = 0;
                            if (nearby.values().stream().noneMatch(peer -> peer.device().seen() >= since)) {
                                // Some access points drop broadcasts. Try one bounded IPv4 pass for this search.
                                if (probes.isEmpty()) {
                                    for (var subnet : subnets) addUnicastTargets(pendingQueries, udp, subnet);
                                } else {
                                    probes.forEach((path, probe) -> addUnicastTargets(pendingQueries, probe, path.subnet()));
                                }
                            }
                        }
                        for (int i = 0; i < 16 && !pendingQueries.isEmpty(); i++) {
                            var target = pendingQueries.removeFirst();
                            query(target.channel(), target.address());
                        }
                        nextQuery = pendingQueries.isEmpty() ? 0 : SystemClock.elapsedRealtime() + 35;
                    }
                    long nextWake = direct == null ? nextQuery : nextQuery == 0 ? nextDirect : Math.min(nextQuery, nextDirect);
                    if (nextWake == 0) events.select();
                    else events.select(Math.max(1, nextWake - SystemClock.elapsedRealtime()));
                    if (closed || events.selectedKeys().isEmpty()) continue;
                    for (Iterator<SelectionKey> ready = events.selectedKeys().iterator(); ready.hasNext();) {
                        var key = ready.next();
                        ready.remove();
                        if (!key.isValid()) continue;
                        var source = (DatagramChannel) key.channel();
                        try {
                            buffer.clear();
                            if (source.receive(buffer) instanceof InetSocketAddress sender)
                                handle(udp, sender, buffer.array(), buffer.position());
                        } catch (Exception invalid) { /* Ignore malformed or unreachable peers. */ }
                    }
                }
            } finally {
                broadcast(udp, subnets, bye, false);
                for (var channel : probes.values()) closeProbe(channel);
            }
        } catch (Exception problem) {
            if (!closed) android.util.Log.w("FW3Peers", "Nearby discovery is unavailable", problem);
        } finally {
            selector = null;
            socket = null;
        }
    }

    private boolean updateProbes(Selector events, Map<LanPath, DatagramChannel> probes) {
        if (connectivity == null) return false;
        var paths = new HashSet<LanPath>();
        for (Network network : connectivity.getAllNetworks()) {
            var capabilities = connectivity.getNetworkCapabilities(network);
            var link = connectivity.getLinkProperties(network);
            if (link == null || capabilities == null || !capabilities.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_VPN)
                || !(capabilities.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)
                  || capabilities.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET))) continue;
            for (var address : link.getLinkAddresses()) {
                var subnet = subnet(address);
                if (subnet != null) paths.add(new LanPath(network, subnet));
            }
        }
        boolean changed = probes.entrySet().removeIf(entry -> {
            if (paths.contains(entry.getKey())) return false;
            closeProbe(entry.getValue());
            return true;
        });
        for (var path : paths) {
            if (probes.containsKey(path)) continue;
            DatagramChannel probe = null;
            try {
                probe = DatagramChannel.open(StandardProtocolFamily.INET);
                path.network().bindSocket(probe.socket());
                probe.setOption(StandardSocketOptions.SO_BROADCAST, true);
                probe.bind(new InetSocketAddress(path.subnet().local(), 0));
                probe.configureBlocking(false);
                probe.register(events, SelectionKey.OP_READ);
                probes.put(path, probe);
                changed = true;
            } catch (Exception unavailable) { if (probe != null) closeProbe(probe); }
        }
        return changed;
    }

    private static void query(DatagramChannel probe, InetAddress broadcast) {
        try { send(probe, QUERY_BYTES, broadcast, PORT); }
        catch (Exception unreachable) { /* The local interface may have just changed. */ }
    }

    private static void closeProbe(DatagramChannel probe) {
        try { probe.close(); } catch (java.io.IOException ignored) {}
    }

    private static Subnet subnet(LinkAddress link) {
        var local = link.getAddress();
        int prefix = link.getPrefixLength();
        if (!(local instanceof Inet4Address) || !lanAddress(local) || prefix <= 0 || prefix >= 32) return null;
        byte[] address = local.getAddress();
        int mask = -1 >>> prefix;
        for (int i = 0; i < address.length; i++) address[i] |= (byte)(mask >>> (8 * (address.length - 1 - i)));
        try { return new Subnet(local, InetAddress.getByAddress(address), prefix); }
        catch (java.net.UnknownHostException impossible) { return null; }
    }

    private Set<Subnet> subnets() {
        var result = new HashSet<Subnet>();
        var path = defaultPath.get();
        if (path != null) {
            for (var link : path.addresses()) {
                var subnet = subnet(link);
                if (subnet != null) result.add(subnet);
            }
        }
        try {
            for (var adapter : java.util.Collections.list(NetworkInterface.getNetworkInterfaces())) {
                if (!adapter.isUp() || adapter.isLoopback()) continue;
                for (var network : adapter.getInterfaceAddresses()) {
                    InetAddress address = network.getBroadcast();
                    InetAddress local = network.getAddress();
                    int prefix = network.getNetworkPrefixLength();
                    if (address != null && local instanceof Inet4Address && lanAddress(local) && prefix > 0 && prefix < 32)
                        result.add(new Subnet(local, address, prefix));
                }
            }
        } catch (Exception ignored) {}
        return result;
    }

    private static void addUnicastTargets(ArrayDeque<QueryTarget> targets, DatagramChannel channel, Subnet subnet) {
        int local = ByteBuffer.wrap(subnet.local().getAddress()).getInt();
        int hostMask = -1 >>> Math.max(subnet.prefix(), 24);
        int first = local & ~hostMask;
        for (int offset = 1; offset < hostMask; offset++) {
            int address = first | offset;
            if (address == local || targets.size() >= 254) continue;
            try {
                targets.add(new QueryTarget(channel, InetAddress.getByAddress(ByteBuffer.allocate(4).putInt(address).array())));
            } catch (java.net.UnknownHostException impossible) { return; }
        }
    }

    private void broadcast(DatagramChannel udp, Set<Subnet> subnets, byte[] presence, boolean probe) {
        try {
            udp.send(ByteBuffer.wrap(presence), BROADCAST);
            if (probe) udp.send(ByteBuffer.wrap(QUERY_BYTES), BROADCAST);
        } catch (java.io.IOException ignored) {}
        for (var subnet : subnets) {
            try {
                send(udp, presence, subnet.broadcast(), PORT);
                if (probe) send(udp, QUERY_BYTES, subnet.broadcast(), PORT);
            } catch (Exception ignored) {}
        }
        for (Device peer : devices()) {
            try {
                InetAddress address = Transport.lanAddress(peer.address());
                send(udp, presence, address, PORT);
                if (probe && paired(peer.key())) send(udp, QUERY_BYTES, address, PORT);
            }
            catch (Exception ignored) {}
        }
    }

    private void handle(DatagramChannel udp, InetSocketAddress sender, byte[] data, int size) throws Exception {
        InetAddress address = sender.getAddress();
        if (!(address instanceof Inet4Address) || !lanAddress(address)) return;
        if (size < QUERY.length()) return;
        String command = new String(data, 0, QUERY.length(), StandardCharsets.US_ASCII);
        if (command.equals(QUERY) && size == QUERY.length()) {
            send(udp, announcement.reply(), address, sender.getPort());
            if (sender.getPort() != PORT && nearby.values().stream()
                    .noneMatch(peer -> peer.device().address().equals(address.getHostAddress())))
                query(udp, address);
            return;
        }
        if (command.equals(DIRECT_OFFER)) {
            receiveWifiOffer(data, size);
            return;
        }
        if (size < NAME_OFFSET || (!command.equals(HELLO) && !command.equals(REPLY) && !command.equals(BYE))) return;
        String key = new String(data, KEY_OFFSET, 64, StandardCharsets.US_ASCII);
        if (!keyValid(key) || ownKey.equals(key)) return;
        String session = new String(data, QUERY.length(), KEY_OFFSET - QUERY.length(), StandardCharsets.ISO_8859_1);
        var direct = directPeer.get();
        boolean fromDirect = direct != null && direct.address().equals(address) && direct.key().equals(key) && paired(key);
        if (command.equals(BYE)) {
            if (size != NAME_OFFSET) return;
            var live = nearby.get(key);
            boolean leftLan = live != null && session.equals(live.session()) &&
                address.getHostAddress().equals(live.device().address()) && nearby.remove(key, live);
            boolean leftDirect = fromDirect && direct.live() != null && session.equals(direct.live().session()) &&
                directPeer.compareAndSet(direct, new DirectPeer(key, address, null));
            if (!leftLan && !leftDirect) return;
            var offer = wifiOffers.get(key);
            if (offer != null && session.equals(offer.session())) wifiOffers.remove(key, offer);
            changed.run();
            return;
        }
        String name = StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(data, NAME_OFFSET, size - NAME_OFFSET)).toString();
        boolean android = name.endsWith(ANDROID_SUFFIX) || DEFAULT_NAME.equals(name);
        if (name.endsWith(ANDROID_SUFFIX)) name = name.substring(0, name.length() - ANDROID_SUFFIX.length());
        if (name.length() > 48 || name.codePoints().allMatch(Character::isWhitespace) ||
                name.codePoints().anyMatch(Character::isISOControl)) return;
        if (nearby.size() >= 64 && !nearby.containsKey(key) && !paired(key)) return;
        var offer = wifiOffers.get(key);
        boolean offerRemoved = offer != null && !offer.session().equals(session) && wifiOffers.remove(key, offer);
        var current = new Device(key, name, address.getHostAddress(), SystemClock.elapsedRealtimeNanos(), android);
        if (fromDirect) {
            if (directPeer.compareAndSet(direct, new DirectPeer(key, address, new LanPeer(current, session))) &&
                (offerRemoved || direct.live() == null || !current.name().equals(direct.live().device().name()))) changed.run();
            if (command.equals(HELLO)) send(udp, announcement.reply(), address, sender.getPort());
            return;
        }
        var old = nearby.put(key, new LanPeer(current, session));
        if (offerRemoved || old == null || !old.device().name().equals(name) || !old.device().address().equals(current.address()) ||
                old.device().android() != current.android())
            changed.run();
        if (command.equals(HELLO)) send(udp, announcement.reply(), address, sender.getPort());
    }

    private void receiveWifiOffer(byte[] data, int size) throws Exception {
        int keyStart = DIRECT_OFFER.length(), signatureStart = keyStart + 72, bodyStart = signatureStart + 64;
        if (size < bodyStart + 19) return;
        byte[] keyBytes = java.util.Arrays.copyOfRange(data, keyStart, signatureStart);
        String key = Transport.hex(Transport.hash(keyBytes));
        var peer = nearby.get(key);
        if (!paired(key) || peer == null) return;
        String session = new String(data, bodyStart, 16, StandardCharsets.ISO_8859_1);
        if (!session.equals(peer.session())) return;
        String[] fields = StandardCharsets.UTF_8.newDecoder()
            .decode(ByteBuffer.wrap(data, bodyStart + 16, size - bodyStart - 16)).toString().split("\t", -1);
        if (fields.length != 3 || fields[1].length() > 48 || fields[1].codePoints().anyMatch(Character::isISOControl)) return;
        long revision = Long.parseLong(fields[0]);
        var old = wifiOffers.get(key);
        if (revision < 0 || (old != null && old.session().equals(session) && old.revision() >= revision)) return;
        byte[] signed = ByteBuffer.allocate(keyStart + size - bodyStart)
            .put(data, 0, keyStart).put(data, bodyStart, size - bodyStart).array();
        if (!Transport.verify(keyBytes, signed, java.util.Arrays.copyOfRange(data, signatureStart, bodyStart))) return;
        wifiOffers.put(key, new WifiOffer(session, revision, fields[1]));
        changed.run();
    }

    private static void send(DatagramChannel socket, byte[] data, InetAddress address, int port) throws Exception {
        socket.send(ByteBuffer.wrap(data), new InetSocketAddress(address, port));
    }

    private static boolean lanAddress(InetAddress address) {
        return address.isSiteLocalAddress() || address.isLinkLocalAddress();
    }

    boolean belongsToLan(InetAddress address) {
        if (!(address instanceof Inet4Address) || !lanAddress(address)) return false;
        int value = ByteBuffer.wrap(address.getAddress()).getInt();
        for (var subnet : subnets()) {
            int local = ByteBuffer.wrap(subnet.local().getAddress()).getInt();
            if (((value ^ local) >>> (32 - subnet.prefix())) == 0) return true;
        }
        return false;
    }

    void announce(InetAddress peer) throws Exception {
        DatagramChannel udp = socket;
        if (udp == null) throw new java.io.IOException("기기 검색이 아직 준비되지 않았습니다.");
        send(udp, announcement.hello(), peer, PORT);
        send(udp, QUERY_BYTES, peer, PORT);
    }

    @Override public synchronized void close() {
        closed = true;
        wake();
        if (watchingNetworks) {
            connectivity.unregisterNetworkCallback(networkEvents);
            watchingNetworks = false;
        }
        if (watchingLan) {
            connectivity.unregisterNetworkCallback(lanEvents);
            watchingLan = false;
        }
        if (relayPresence != null) relayPresence.stop();
        relayPresence = null;
        relayStates.clear();
    }
}
