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
import java.net.Inet6Address;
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
import java.util.ArrayList;
import java.util.Comparator;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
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
    private static final Object DISCOVERY_PORT_LOCK = new Object();
    private static final InetAddress BROADCAST = new InetSocketAddress("255.255.255.255", PORT).getAddress();
    private static final String QUERY = "FW3Transfer/3?";
    private static final byte[] QUERY_BYTES = QUERY.getBytes(StandardCharsets.US_ASCII);
    private static final String BYE = "FW3Transfer/6-";
    private static final String VERSION_HELLO = "FW3Transfer/6+", VERSION_REPLY = "FW3Transfer/6=";
    private static final String DIRECT_OFFER = "FW3Transfer/3W";
    private static final String DIRECT_MEMBER = "FW3Transfer/3M";
    private static final java.util.regex.Pattern APP_VERSION = java.util.regex.Pattern.compile("[0-9]+\\.[0-9]+\\.[0-9]+");
    static final String DEFAULT_NAME = "FW3 Android";
    private static final String ANDROID_SUFFIX = "\u2063";
    private static final int KEY_OFFSET = QUERY.length() + 16;
    private static final int NAME_OFFSET = KEY_OFFSET + 64;
    private final SharedPreferences settings;
    private final ConnectivityManager connectivity;
    private final Runnable changed, routeChanged;
    private final Map<String, LanPeer> nearby = new ConcurrentHashMap<>();
    private final Map<String, WifiOffer> wifiOffers = new ConcurrentHashMap<>();
    private final Map<WifiSource, PendingWifiOffer> pendingWifiOffers = new LinkedHashMap<>();
    private final Set<PresenceSession> retiredSessions = new LinkedHashSet<>();
    private final byte[] nonce, bye;
    private volatile Announcement announcement;
    private final String ownKey;
    private final Transport identitySigner;
    private final String appVersion;
    private volatile DatagramChannel socket;
    private volatile Selector selector;
    private volatile boolean closed;
    private final AtomicBoolean advertiseRequested = new AtomicBoolean();
    private final AtomicBoolean directChanged = new AtomicBoolean();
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
    private boolean started;
    private Thread discoveryWorker;
    private RelayRoute relayRoute;
    private RelayPresence relayPresence;
    private final Map<String, Boolean> relayStates = new ConcurrentHashMap<>();

    private record Announcement(String name, byte[] hello, byte[] reply) {}
    private record PresenceSession(String key, String session) {}
    private record LanPeer(Device device, String session, long revision) {
        boolean newerThan(LanPeer other) {
            return other != null && session.equals(other.session()) && revision > other.revision();
        }

        LanPeer withLatestMetadata(LanPeer other) {
            if (other == null || !other.newerThan(this)) return this;
            var latest = other.device();
            return new LanPeer(new Device(device.key(), latest.name(), device.address(), device.seen(),
                latest.android(), latest.appVersion(), latest.hasApps(), latest.linuxDevice(), latest.linuxLogin()),
                session, other.revision());
        }
    }
    private record WifiOffer(String session, InetAddress sender, long revision, String deviceName, Inet6Address linkLocal) {}
    private record WifiSource(String key, String session, InetAddress sender) {}
    private record PendingWifiOffer(WifiOffer offer, long expires) {}
    private record DirectPeer(WifiDirectLink.Route route, LanPeer live, String pendingOfferSession) {
        String key() { return route.key(); }
        InetAddress address() { return route.address(); }
        String session() { return live == null ? pendingOfferSession : live.session(); }
    }
    private record MemberOffer(WifiDirectLink.Route route, String linkLocal, Set<InetAddress> targets, byte[] packet) {}
    private record Subnet(InetAddress local, InetAddress broadcast, int prefix) {}
    private record NetworkPath(Network network, Set<LinkAddress> addresses) {}
    private record LanPath(Network network, Subnet subnet) {}

    record Device(String key, String name, String address, long seen, boolean android, String appVersion,
                  boolean hasApps, boolean linuxDevice, boolean linuxLogin) {
        Device(String key, String name, String address, long seen, boolean android) {
            this(key, name, address, seen, android, "", false, false, false);
        }
        Device(String key, String name, String address, long seen) {
            this(key, name, address, seen, DEFAULT_NAME.equals(name));
        }
        boolean online() { return seen != 0; }
        boolean sameMetadata(Device other) {
            return name.equals(other.name) && android == other.android &&
                appVersion.equals(other.appVersion) && hasApps == other.hasApps && linuxDevice == other.linuxDevice &&
                linuxLogin == other.linuxLogin;
        }

        boolean sameRow(Device other) {
            return key.equals(other.key) && address.equals(other.address) && online() == other.online() && sameMetadata(other);
        }
    }

    PeerDirectory(SharedPreferences settings, ConnectivityManager connectivity, String ownKey,
                  java.security.KeyStore.PrivateKeyEntry identity, String name, String appVersion,
                  Runnable changed, Runnable routeChanged) {
        this.settings = settings;
        this.connectivity = connectivity;
        this.changed = changed;
        this.routeChanged = routeChanged;
        this.ownKey = ownKey;
        this.identitySigner = new Transport(identity);
        if (!validAppVersion(appVersion)) throw new IllegalArgumentException("Invalid app version");
        this.appVersion = appVersion;
        nonce = Transport.nonce();
        setName(name);
        bye = packet(BYE, nonce, ownKey);
    }

    private long presenceRevision;

    synchronized void setName(String name) {
        if (announcement != null && Objects.equals(announcement.name(), name)) return;
        String versioned = ownKey + (++presenceRevision) + "\t" + appVersion + "\t0\t" + name + ANDROID_SUFFIX;
        announcement = new Announcement(name, packet(VERSION_HELLO, nonce, versioned), packet(VERSION_REPLY, nonce, versioned));
        advertiseRequested.set(true);
        wake();
    }

    private static byte[] packet(String magic, byte[] nonce, String body) {
        byte[] payload = body.getBytes(StandardCharsets.UTF_8);
        return ByteBuffer.allocate(magic.length() + nonce.length + payload.length)
            .put(magic.getBytes(StandardCharsets.US_ASCII)).put(nonce).put(payload).array();
    }

    static boolean keyValid(String key) { return key != null && key.matches("[0-9a-f]{64}"); }

    private static boolean validAppVersion(String version) {
        return version != null && version.length() <= 24 && APP_VERSION.matcher(version).matches();
    }

    boolean paired(String key) { return keyValid(key) && settings.contains("peer." + key); }
    boolean automatic(String key) { return paired(key) && settings.getBoolean("auto." + key, false); }

    void remember(Device peer) throws Exception {
        if (!keyValid(peer.key())) throw new IllegalArgumentException("기기 키를 확인하세요.");
        Transport.lanAddress(peer.address());
        settings.edit().putString("peer." + peer.key(), new JSONObject()
            .put("name", peer.name()).put("address", peer.address()).put("android", peer.android())
            .put("linux", peer.linuxDevice()).put("linuxLogin", peer.linuxLogin()).toString()).apply();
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
                    // Retry the relay without interrupting local transfers.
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
        wifiOffers.remove(key);
        updateRelayPresence();
        changed.run();
    }

    Device device(String key) {
        if (!keyValid(key)) return null;
        var direct = directPeer.get();
        if (direct != null && direct.live() != null && direct.key().equals(key) && paired(key)) {
            var connected = direct.live().device();
            var lan = nearby.get(key);
            if (lan != null && lan.newerThan(direct.live())) {
                var latest = lan.device();
                if (!latest.sameMetadata(connected))
                    return new Device(key, latest.name(), connected.address(), connected.seen(),
                                      latest.android(), latest.appVersion(), latest.hasApps(), latest.linuxDevice(),
                                      latest.linuxLogin());
            }
            return connected;
        }
        return lanDevice(key);
    }

    Device lanDevice(String key) {
        if (!keyValid(key)) return null;
        LanPeer entry = nearby.get(key);
        Device live = entry == null ? null : entry.device();
        if (live != null && live.online()) return live;
        String value = settings.getString("peer." + key, "");
        if (value.isEmpty()) return null;
        try {
            var saved = new JSONObject(value);
            String name = saved.getString("name");
            return new Device(key, name, saved.getString("address"), 0,
                saved.optBoolean("android", DEFAULT_NAME.equals(name)), "", false, saved.optBoolean("linux"),
                saved.optBoolean("linuxLogin"));
        } catch (Exception ignored) { return null; }
    }

    private static boolean matchingLanPeer(LanPeer peer, String session, InetAddress sender) {
        return peer != null && session.equals(peer.session()) && sender.getHostAddress().equals(peer.device().address());
    }

    private boolean matchingLiveWifiSource(String key, String session, InetAddress sender) {
        if (!paired(key)) return false;
        if (matchingLanPeer(nearby.get(key), session, sender)) return true;
        var direct = directPeer.get();
        return direct != null && direct.key().equals(key) && direct.address().equals(sender) &&
            direct.live() != null && session.equals(direct.live().session());
    }

    private boolean matchingWifiPeer(String key, String session, InetAddress sender) {
        if (!paired(key)) return false;
        var lan = nearby.get(key);
        if (matchingLanPeer(lan, session, sender)) return true;
        var direct = directPeer.get();
        return direct != null && direct.key().equals(key) &&
            session.equals(direct.session()) &&
            (direct.live() != null || lan == null || session.equals(lan.session()));
    }

    private boolean pruneWifiOffer(String key) {
        var offer = wifiOffers.get(key);
        return offer != null && !matchingWifiPeer(key, offer.session(), offer.sender()) && wifiOffers.remove(key, offer);
    }

    private boolean pruneWifiOffers() {
        return wifiOffers.entrySet().removeIf(entry ->
            !matchingWifiPeer(entry.getKey(), entry.getValue().session(), entry.getValue().sender()));
    }

    private void expireRefresh(long since) {
        boolean staleLan = nearby.entrySet().removeIf(entry -> entry.getValue().device().seen() < since);
        var direct = directPeer.get();
        boolean staleDirect = direct != null && direct.live() != null && direct.live().device().seen() < since &&
            directPeer.compareAndSet(direct, new DirectPeer(direct.route(), null, direct.session()));
        boolean staleOffers = pruneWifiOffers();
        if (staleLan || staleDirect || staleOffers) changed.run();
    }

    Inet6Address wifiDirectLinkLocal(String key) {
        var offer = wifiOffers.get(key);
        if (offer != null && !matchingWifiPeer(key, offer.session(), offer.sender())) return null;
        return offer == null ? null : offer.linkLocal();
    }

    Map<String, String> wifiDirectNames() {
        var names = new java.util.TreeMap<String, String>();
        wifiOffers.forEach((key, offer) -> {
            if (!offer.deviceName().isEmpty() && matchingWifiPeer(key, offer.session(), offer.sender()))
                names.put(key, offer.deviceName());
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
            entry.device().seen() <= started && nearby.remove(key, entry)) {
            pruneWifiOffer(key);
            changed.run();
        }
    }

    private void wake() {
        var active = selector;
        if (active != null) active.wakeup();
    }

    private synchronized void wakeDiscovery() {
        if (!started || closed) return;
        if (discoveryWorker == null) {
            networkChanged.set(true);
            refreshRequested.set(true);
            discoveryWorker = new Thread(this::discover, "FW3 nearby devices");
            discoveryWorker.start();
        } else wake();
    }

    void refresh() {
        refreshRequested.set(true);
        wakeDiscovery();
    }

    void directRoute(WifiDirectLink.Route route) {
        var current = directPeer.get();
        if (Objects.equals(current == null ? null : current.route(), route)) return;
        String offeredSession = null;
        if (route != null) {
            var offer = wifiOffers.get(route.key());
            if (offer != null && paired(route.key()) && matchingLanPeer(nearby.get(route.key()), offer.session(), offer.sender()))
                offeredSession = offer.session();
        }
        directPeer.set(route == null ? null : new DirectPeer(route, null, offeredSession));
        if (current != null) pruneWifiOffer(current.key());
        directChanged.set(true);
        wake();
        changed.run();
    }

    private void onNetworkPathChanged() {
        if (closed) return;
        networkChanged.set(true);
        wakeDiscovery();
        routeChanged.run();
    }

    private void refreshLanPaths() {
        if (closed) return;
        networkChanged.set(true);
        wakeDiscovery();
    }

    synchronized void start() {
        if (closed || started) return;
        started = true;
        if (connectivity != null) {
            try {
                Network network = connectivity.getActiveNetwork();
                LinkProperties link = network == null ? null : connectivity.getLinkProperties(network);
                if (link != null) defaultPath.set(new NetworkPath(network, new HashSet<>(link.getLinkAddresses())));
                connectivity.registerDefaultNetworkCallback(networkEvents);
                watchingNetworks = true;
            } catch (RuntimeException unavailable) {
                android.util.Log.w("FW3Peers", "Default network notifications are unavailable", unavailable);
            }
            try {
                connectivity.registerNetworkCallback(new NetworkRequest.Builder()
                    .addTransportType(NetworkCapabilities.TRANSPORT_WIFI)
                    .addTransportType(NetworkCapabilities.TRANSPORT_ETHERNET).build(), lanEvents);
                watchingLan = true;
            } catch (RuntimeException unavailable) {
                android.util.Log.w("FW3Peers", "Local network notifications are unavailable", unavailable);
            }
        }
        wakeDiscovery();
    }

    private void discover() {
        try {
            // A service restart can overlap the old worker's final departure announcement.
            synchronized (DISCOVERY_PORT_LOCK) {
                if (!closed) discoverOnPort();
            }
        } finally {
            synchronized (this) {
                discoveryWorker = null;
            }
        }
    }

    private void discoverOnPort() {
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
            long refreshStarted = 0, refreshDeadline = 0;
            MemberOffer member = null;
            long memberRevision = 0;
            NetworkPath lastPath = defaultPath.get();
            try {
                while (!closed) {
                    boolean request = refreshRequested.getAndSet(false);
                    boolean announce = advertiseRequested.getAndSet(false);
                    boolean routeChanged = directChanged.getAndSet(false);
                    boolean networkUpdated = networkChanged.getAndSet(false);
                    if (networkUpdated) {
                        try { request |= updateProbes(events, probes); }
                        catch (RuntimeException unavailable) {
                            android.util.Log.w("FW3Peers", "Local network paths are unavailable", unavailable);
                        }
                        var current = subnets();
                        var path = defaultPath.get();
                        if (!current.equals(subnets) || !Objects.equals(path, lastPath)) {
                            boolean changedLan = !nearby.isEmpty();
                            nearby.clear();
                            pendingWifiOffers.clear();
                            boolean changedOffers = pruneWifiOffers();
                            if (changedLan || changedOffers) changed.run();
                            subnets = current;
                            lastPath = path;
                            request = true;
                        }
                    }
                    if (request) {
                        refreshStarted = SystemClock.elapsedRealtimeNanos();
                        refreshDeadline = SystemClock.elapsedRealtime() + 1200;
                    }
                    if (request || announce || routeChanged)
                        broadcast(udp, subnets, announcement.hello(), request);
                    if (request)
                        probes.forEach((path, probe) -> query(probe, path.subnet().broadcast()));

                    var direct = directPeer.get();
                    try {
                        if (member != null && (direct == null || !member.route().equals(direct.route()))) {
                            var previous = member;
                            member = null;
                            publishMember(udp, previous.targets(), memberPacket(previous.route().key(), "", ++memberRevision));
                        }
                        if (direct != null && (routeChanged || networkUpdated || request || announce || member == null)) {
                            String linkLocal = memberAddress(direct.route());
                            var targets = memberTargets(direct.route());
                            if (member != null && targets.size() == 1) targets.addAll(member.targets());
                            byte[] packet = member == null || !linkLocal.equals(member.linkLocal()) ?
                                memberPacket(direct.key(), linkLocal, ++memberRevision) : member.packet();
                            member = new MemberOffer(direct.route(), linkLocal, targets, packet);
                            publishMember(udp, targets, packet);
                        }
                    } catch (Exception unavailable) {
                        android.util.Log.w("FW3Peers", "Wi-Fi Direct route could not be advertised", unavailable);
                    }
                    if (refreshDeadline != 0 && SystemClock.elapsedRealtime() >= refreshDeadline) {
                        refreshDeadline = 0;
                        expireRefresh(refreshStarted);
                    }
                    if (refreshDeadline == 0) events.select();
                    else events.select(Math.max(1, refreshDeadline - SystemClock.elapsedRealtime()));
                    if (closed || events.selectedKeys().isEmpty()) continue;
                    for (Iterator<SelectionKey> ready = events.selectedKeys().iterator(); ready.hasNext();) {
                        var key = ready.next();
                        ready.remove();
                        if (!key.isValid()) continue;
                        var source = (DatagramChannel) key.channel();
                        try {
                            buffer.clear();
                            if (source.receive(buffer) instanceof InetSocketAddress sender)
                                handle(udp, sender, buffer.array(), buffer.position(), member);
                        } catch (Exception invalid) { /* Ignore malformed or unreachable peers. */ }
                    }
                }
            } finally {
                try {
                    if (closed) {
                        broadcast(udp, subnets, bye, false);
                        if (member != null) {
                            try { send(udp, bye, member.route().address(), PORT); }
                            catch (Exception unreachable) {}
                        }
                    }
                } finally {
                    for (var channel : probes.values()) closeProbe(channel);
                }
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

    private void broadcast(DatagramChannel udp, Set<Subnet> subnets, byte[] presence, boolean probe) {
        advertisementTargets(subnets, probe).forEach((address, query) -> {
            try {
                send(udp, presence, address, PORT);
                if (query) send(udp, QUERY_BYTES, address, PORT);
            } catch (Exception ignored) {}
        });
    }

    private Map<InetAddress, Boolean> advertisementTargets(Set<Subnet> subnets, boolean probe) {
        var targets = new LinkedHashMap<InetAddress, Boolean>();
        targets.put(BROADCAST, probe);
        for (var subnet : subnets) targets.put(subnet.broadcast(), probe);
        nearby.forEach((key, peer) -> addAdvertisementTarget(targets, peer.device().address(), probe && paired(key)));
        for (String setting : settings.getAll().keySet()) {
            if (!setting.startsWith("peer.")) continue;
            String key = setting.substring(5);
            if (nearby.containsKey(key)) continue;
            var peer = lanDevice(key);
            if (peer != null) addAdvertisementTarget(targets, peer.address(), probe);
        }
        var direct = directPeer.get();
        if (direct != null && direct.live() != null && paired(direct.key()))
            addAdvertisementTarget(targets, direct.live().device().address(), probe);
        return targets;
    }

    private static void addAdvertisementTarget(Map<InetAddress, Boolean> targets, String address, boolean query) {
        try { targets.merge(Transport.lanAddress(address), query, Boolean::logicalOr); }
        catch (Exception ignored) { /* External and invalid saved addresses cannot receive LAN broadcasts. */ }
    }

    private void handle(DatagramChannel udp, InetSocketAddress sender, byte[] data, int size,
                        MemberOffer member) throws Exception {
        InetAddress address = sender.getAddress();
        if (!(address instanceof Inet4Address) || !lanAddress(address)) return;
        if (size < QUERY.length()) return;
        String command = new String(data, 0, QUERY.length(), StandardCharsets.US_ASCII);
        if (command.equals(QUERY) && size == QUERY.length()) {
            var current = announcement;
            send(udp, current.reply(), address, sender.getPort());
            var direct = directPeer.get();
            if (member != null && direct != null && member.route().equals(direct.route()) &&
                    paired(direct.key()) && memberTargets(member.route()).contains(address))
                send(udp, member.packet(), address, sender.getPort());
            return;
        }
        if (command.equals(DIRECT_OFFER)) {
            if (sender.getPort() == PORT) receiveWifiOffer(data, size, address);
            return;
        }
        boolean versioned = command.equals(VERSION_HELLO) || command.equals(VERSION_REPLY);
        if (size < NAME_OFFSET || (!versioned && !command.equals(BYE))) return;
        String key = new String(data, KEY_OFFSET, 64, StandardCharsets.US_ASCII);
        if (!keyValid(key) || ownKey.equals(key)) return;
        String session = new String(data, QUERY.length(), KEY_OFFSET - QUERY.length(), StandardCharsets.ISO_8859_1);
        var presence = new PresenceSession(key, session);
        if (retiredSessions.contains(presence)) return;
        var direct = directPeer.get();
        boolean fromDirect = direct != null && direct.address().equals(address) && direct.key().equals(key) && paired(key);
        if (command.equals(BYE)) {
            if (size != NAME_OFFSET) return;
            retireSession(key, session);
            var live = nearby.get(key);
            boolean leftLan = live != null && session.equals(live.session()) &&
                nearby.remove(key, live);
            boolean leftDirect = direct != null && direct.key().equals(key) &&
                session.equals(direct.session()) &&
                directPeer.compareAndSet(direct, new DirectPeer(direct.route(), null, null));
            if (!leftLan && !leftDirect) return;
            pruneWifiOffer(key);
            changed.run();
            return;
        }
        String name = StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(data, NAME_OFFSET, size - NAME_OFFSET)).toString();
        int revisionEnd = name.indexOf('\t');
        if (revisionEnd < 1 || revisionEnd > 19 ||
                !name.substring(0, revisionEnd).chars().allMatch(c -> c >= '0' && c <= '9')) return;
        long revision = Long.parseLong(name.substring(0, revisionEnd));
        if (revision == 0) return;
        name = name.substring(revisionEnd + 1);
        int separator = name.indexOf('	');
        if (separator < 0 || !validAppVersion(name.substring(0, separator))) return;
        String version = name.substring(0, separator);
        name = name.substring(separator + 1);
        if (name.length() < 2 || name.charAt(1) != '\t' || name.charAt(0) < '0' || name.charAt(0) > '3') return;
        boolean hasApps = name.charAt(0) == '1';
        boolean linuxLogin = name.charAt(0) == '3';
        boolean linuxDevice = linuxLogin || name.charAt(0) == '2';
        name = name.substring(2);
        boolean android = name.endsWith(ANDROID_SUFFIX);
        if (android && linuxDevice) return;
        if (android) name = name.substring(0, name.length() - ANDROID_SUFFIX.length());
        if (name.length() > 48 || name.codePoints().allMatch(Character::isWhitespace) ||
                name.codePoints().anyMatch(Character::isISOControl)) return;
        if (nearby.size() >= 64 && !nearby.containsKey(key) && !paired(key)) return;
        var current = new Device(key, name, address.getHostAddress(), SystemClock.elapsedRealtimeNanos(),
                                 android, version, hasApps, linuxDevice, linuxLogin);
        var received = new LanPeer(current, session, revision);
        boolean updated = mergePresence(received, direct, fromDirect);
        if (acceptPendingWifiOffer(key, session, address) || updated) changed.run();
        replyToHello(udp, command, sender);
    }

    private void retireSession(String key, String session) {
        if (session != null && retiredSessions.add(new PresenceSession(key, session)) && retiredSessions.size() > 256) {
            var oldest = retiredSessions.iterator();
            oldest.next();
            oldest.remove();
        }
    }

    private boolean mergePresence(LanPeer received, DirectPeer direct, boolean fromDirect) {
        var key = received.device().key();
        var session = received.session();
        var old = nearby.get(key);
        if (fromDirect) {
            var previous = direct.live();
            received = received.withLatestMetadata(old);
            if ((previous != null && previous.newerThan(received)) ||
                !directPeer.compareAndSet(direct, new DirectPeer(direct.route(), received, null))) return false;
            if (!session.equals(direct.session())) retireSession(key, direct.session());
            if (old != null) {
                if (!session.equals(old.session())) {
                    retireSession(key, old.session());
                    nearby.remove(key, old);
                } else if (received.newerThan(old)) {
                    nearby.replace(key, old, old.withLatestMetadata(received));
                }
            }
            return pruneWifiOffer(key) || previous == null || !session.equals(previous.session()) ||
                received.revision() != previous.revision() || !received.device().sameMetadata(previous.device());
        }
        var directLive = direct != null && direct.key().equals(key) ? direct.live() : null;
        received = received.withLatestMetadata(directLive);
        if (old != null && old.newerThan(received)) return false;
        if (old != null && !session.equals(old.session())) retireSession(key, old.session());
        boolean replacedDirect = direct != null && direct.key().equals(key) &&
            direct.session() != null && !session.equals(direct.session());
        if (replacedDirect) {
            retireSession(key, direct.session());
            directPeer.compareAndSet(direct, new DirectPeer(direct.route(), null, null));
        }
        nearby.put(key, received);
        if (received.newerThan(directLive)) {
            var updated = directLive.withLatestMetadata(received);
            directPeer.compareAndSet(direct, new DirectPeer(direct.route(), updated, null));
        }
        var current = received.device();
        return pruneWifiOffer(key) || replacedDirect || old == null || !session.equals(old.session()) ||
            received.revision() != old.revision() || !old.device().address().equals(current.address()) ||
            !current.sameMetadata(old.device());
    }

    private void replyToHello(DatagramChannel udp, String command, InetSocketAddress sender) throws Exception {
        if (command.equals(VERSION_HELLO))
            send(udp, announcement.reply(), sender.getAddress(), sender.getPort());
    }

    private void sendHello(DatagramChannel udp, InetAddress peer) throws Exception {
        var current = announcement;
        send(udp, current.hello(), peer, PORT);
    }

    private void receiveWifiOffer(byte[] data, int size, InetAddress sender) throws Exception {
        int keyStart = DIRECT_OFFER.length(), signatureStart = keyStart + 72, bodyStart = signatureStart + 64;
        if (size < bodyStart + 19) return;
        byte[] keyBytes = java.util.Arrays.copyOfRange(data, keyStart, signatureStart);
        String key = Transport.hex(Transport.hash(keyBytes));
        String session = new String(data, bodyStart, 16, StandardCharsets.ISO_8859_1);
        if (!paired(key) || retiredSessions.contains(new PresenceSession(key, session))) return;
        String[] fields = StandardCharsets.UTF_8.newDecoder()
            .decode(ByteBuffer.wrap(data, bodyStart + 16, size - bodyStart - 16)).toString().split("\t", -1);
        if (fields.length != 3 || fields[1].length() > 48 || fields[1].codePoints().anyMatch(Character::isISOControl)) return;
        long revision = Long.parseLong(fields[0]);
        var old = wifiOffers.get(key);
        if (revision < 0 || (old != null && old.session().equals(session) && old.revision() >= revision)) return;
        byte[] signed = ByteBuffer.allocate(keyStart + size - bodyStart)
            .put(data, 0, keyStart).put(data, bodyStart, size - bodyStart).array();
        if (!Transport.verify(keyBytes, signed, java.util.Arrays.copyOfRange(data, signatureStart, bodyStart))) return;
        Inet6Address linkLocal = null;
        if (!fields[2].isEmpty()) {
            if (!fields[2].matches("[0-9a-fA-F:]{2,39}") || !fields[2].contains(":")) return;
            if (!(InetAddress.getByName(fields[2]) instanceof java.net.Inet6Address parsed) || !parsed.isLinkLocalAddress()) return;
            linkLocal = parsed;
        }
        var verified = new WifiOffer(session, sender, revision, fields[1], linkLocal);
        if (matchingLiveWifiSource(key, session, sender)) {
            if (publishWifiOffer(key, verified)) changed.run();
        } else rememberPendingWifiOffer(key, verified);
    }

    private boolean publishWifiOffer(String key, WifiOffer offer) {
        return wifiOffers.compute(key, (id, current) -> {
            if (!matchingLiveWifiSource(id, offer.session(), offer.sender()) ||
                (current != null && current.session().equals(offer.session()) && current.revision() >= offer.revision()))
                return current;
            return offer;
        }) == offer;
    }

    private void rememberPendingWifiOffer(String key, WifiOffer offer) {
        long now = SystemClock.elapsedRealtime();
        pendingWifiOffers.values().removeIf(entry -> entry.expires() <= now);
        var source = new WifiSource(key, offer.session(), offer.sender());
        var previous = pendingWifiOffers.get(source);
        if (previous != null && previous.offer().revision() >= offer.revision()) return;
        pendingWifiOffers.remove(source);
        if (pendingWifiOffers.size() == 64) {
            var oldest = pendingWifiOffers.keySet().iterator();
            oldest.next();
            oldest.remove();
        }
        pendingWifiOffers.put(source, new PendingWifiOffer(offer, now + 2_000));
    }

    private boolean acceptPendingWifiOffer(String key, String session, InetAddress sender) {
        var pending = pendingWifiOffers.remove(new WifiSource(key, session, sender));
        return pending != null && pending.expires() > SystemClock.elapsedRealtime() && publishWifiOffer(key, pending.offer());
    }

    private static void send(DatagramChannel socket, byte[] data, InetAddress address, int port) throws Exception {
        socket.send(ByteBuffer.wrap(data), new InetSocketAddress(address, port));
    }

    private static boolean lanAddress(InetAddress address) {
        return address.isSiteLocalAddress() || address.isLinkLocalAddress();
    }

    private static NetworkInterface directInterface(WifiDirectLink.Route route) throws java.net.SocketException {
        return route.interfaceName() == null ? null : NetworkInterface.getByName(route.interfaceName());
    }

    private static String memberAddress(WifiDirectLink.Route route) {
        try {
            var network = directInterface(route);
            if (network != null && network.isUp()) {
                for (var address : java.util.Collections.list(network.getInetAddresses())) {
                    if (address instanceof Inet6Address && address.isLinkLocalAddress())
                        return address.getHostAddress().split("%", 2)[0];
                }
            }
        } catch (java.net.SocketException ignored) {}
        return "";
    }

    private byte[] memberPacket(String owner, String linkLocal, long revision) throws Exception {
        byte[] transcript = packet(DIRECT_MEMBER, nonce, revision + "\t" + owner + "\t" + linkLocal);
        byte[] key = identitySigner.publicKey(), proof = identitySigner.sign(transcript);
        int magic = DIRECT_MEMBER.length();
        return ByteBuffer.allocate(transcript.length + key.length + proof.length)
            .put(transcript, 0, magic).put(key).put(proof).put(transcript, magic, transcript.length - magic).array();
    }

    private Set<InetAddress> memberTargets(WifiDirectLink.Route route) {
        var addresses = new HashSet<InetAddress>();
        addresses.add(route.address());
        var peer = nearby.get(route.key());
        if (peer != null) {
            try { addresses.add(Transport.lanAddress(peer.device().address())); }
            catch (Exception ignored) {}
        }
        return addresses;
    }

    private void publishMember(DatagramChannel udp, Set<InetAddress> targets, byte[] member) {
        for (var address : targets) {
            try {
                sendHello(udp, address);
                send(udp, member, address, PORT);
            } catch (Exception unreachable) {}
        }
    }

    boolean belongsToDirectOwner(String key, InetAddress address) {
        var direct = directPeer.get();
        if (direct == null || !direct.key().equals(key) || !paired(key) || !(address instanceof Inet6Address link) ||
            !link.isLinkLocalAddress()) return false;
        try {
            var network = directInterface(direct.route());
            if (network == null || !network.isUp()) return false;
            if (link.getScopeId() != 0) return link.getScopeId() == network.getIndex();
            return link.equals(wifiDirectLinkLocal(key));
        } catch (java.net.SocketException ignored) { return false; }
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

    synchronized void announce(InetAddress peer) throws Exception {
        DatagramChannel udp = socket;
        if (closed || udp == null) throw new java.io.IOException("기기 검색이 아직 준비되지 않았습니다.");
        sendHello(udp, peer);
        send(udp, QUERY_BYTES, peer, PORT);
    }

    @Override public synchronized void close() {
        if (closed) return;
        closed = true;
        wake();
        if (watchingNetworks) {
            watchingNetworks = false;
            unregister(networkEvents);
        }
        if (watchingLan) {
            watchingLan = false;
            unregister(lanEvents);
        }
        if (relayPresence != null) relayPresence.stop();
        relayPresence = null;
        relayStates.clear();
    }

    private void unregister(ConnectivityManager.NetworkCallback callback) {
        try { connectivity.unregisterNetworkCallback(callback); }
        catch (IllegalArgumentException unavailable) {
            android.util.Log.w("FW3Peers", "Network callback was already unregistered", unavailable);
        }
    }
}
