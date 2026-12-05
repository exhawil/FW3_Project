package com.fw3.transfer.viewer;

import android.content.SharedPreferences;
import android.os.SystemClock;
import org.json.JSONObject;

import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.NetworkInterface;
import java.net.SocketTimeoutException;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;

final class PeerDirectory implements AutoCloseable {
    static final int PORT = 47639;
    private static final String QUERY = "FW3Transfer/3?";
    private static final String HELLO = "FW3Transfer/3+", REPLY = "FW3Transfer/3=", BYE = "FW3Transfer/3-";
    static final String DEFAULT_NAME = "FW3 Android";
    private static final String ANDROID_SUFFIX = "\u2063";
    private static final long EXPIRY_MS = 45_000;
    private static final int KEY_OFFSET = QUERY.length() + 16;
    private static final int NAME_OFFSET = KEY_OFFSET + 64;
    private final SharedPreferences settings;
    private final Runnable changed;
    private final Map<String, Device> nearby = new ConcurrentHashMap<>();
    private final byte[] nonce, bye;
    private volatile Announcement announcement;
    private final String ownKey;
    private volatile DatagramSocket socket;
    private volatile boolean closed;
    private volatile boolean refreshRequested = true;

    private record Announcement(byte[] hello, byte[] reply) {}

    record Device(String key, String name, String address, long seen, boolean android) {
        Device(String key, String name, String address, long seen) {
            this(key, name, address, seen, DEFAULT_NAME.equals(name));
        }
        boolean online() { return seen != 0 && SystemClock.elapsedRealtime() - seen < EXPIRY_MS; }
    }

    PeerDirectory(SharedPreferences settings, String ownKey, String name, Runnable changed) {
        this.settings = settings;
        this.changed = changed;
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

    void automatic(String key, boolean enabled) {
        if (paired(key)) settings.edit().putBoolean("auto." + key, enabled).apply();
        changed.run();
    }

    void forget(String key) {
        settings.edit().remove("peer." + key).remove("auto." + key).apply();
        changed.run();
    }

    Device device(String key) {
        if (!keyValid(key)) return null;
        Device live = nearby.get(key);
        if (live != null && live.online()) return live;
        String value = settings.getString("peer." + key, "");
        if (value.isEmpty()) return null;
        try {
            var saved = new JSONObject(value);
            String name = saved.getString("name");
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
        for (Device peer : nearby.values()) if (peer.online()) result.put(peer.key(), peer);
        var ordered = new ArrayList<>(result.values());
        ordered.sort(Comparator.comparing(Device::online).reversed()
            .thenComparing(p -> automatic(p.key()) ? 0 : 1).thenComparing(Device::name));
        return ordered;
    }

    void refresh() { refreshRequested = true; }

    void start() { new Thread(this::discover, "FW3 nearby devices").start(); }

    private void discover() {
        try (var udp = new DatagramSocket(PORT)) {
            socket = udp;
            udp.setBroadcast(true);
            udp.setSoTimeout(850);
            byte[] buffer = new byte[512];
            long nextProbe = 0;
            try {
                while (!closed) {
                    long now = SystemClock.elapsedRealtime();
                    if (refreshRequested || now >= nextProbe) {
                        refreshRequested = false;
                        nextProbe = now + 14_000;
                        broadcast(udp, announcement.hello(), true);
                    }
                    if (nearby.values().removeIf(peer -> !peer.online())) changed.run();
                    var message = new DatagramPacket(buffer, buffer.length);
                    try { udp.receive(message); }
                    catch (SocketTimeoutException ignored) { continue; }
                    try { handle(udp, message); }
                    catch (Exception invalid) { /* Ignore malformed or unreachable peers. */ }
                }
            } finally { broadcast(udp, bye, false); }
        } catch (Exception problem) {
            if (!closed) android.util.Log.w("FW3Peers", "Nearby discovery is unavailable", problem);
        } finally { socket = null; }
    }

    private void broadcast(DatagramSocket udp, byte[] presence, boolean probe) {
        byte[] query = QUERY.getBytes(StandardCharsets.US_ASCII);
        try {
            for (var adapter : java.util.Collections.list(NetworkInterface.getNetworkInterfaces())) {
                if (!adapter.isUp() || adapter.isLoopback()) continue;
                for (var network : adapter.getInterfaceAddresses()) {
                    InetAddress address = network.getBroadcast();
                    if (address != null && network.getAddress().isSiteLocalAddress()) {
                        send(udp, presence, address, PORT);
                        if (probe) send(udp, query, address, PORT);
                    }
                }
            }
        } catch (Exception ignored) {}
        for (Device peer : devices()) {
            try {
                InetAddress address = Transport.lanAddress(peer.address());
                send(udp, presence, address, PORT);
                if (probe && paired(peer.key())) send(udp, query, address, PORT);
            }
            catch (Exception ignored) {}
        }
    }

    private void handle(DatagramSocket udp, DatagramPacket message) throws Exception {
        InetAddress address = message.getAddress();
        if (!(address instanceof Inet4Address) || (!address.isSiteLocalAddress() && !address.isLinkLocalAddress()))
            return;
        byte[] data = message.getData();
        int size = message.getLength();
        if (size < QUERY.length()) return;
        String command = new String(data, 0, QUERY.length(), StandardCharsets.US_ASCII);
        if (command.equals(QUERY) && size == QUERY.length()) {
            send(udp, announcement.reply(), address, message.getPort());
            return;
        }
        if (size < NAME_OFFSET || (!command.equals(HELLO) && !command.equals(REPLY) && !command.equals(BYE))) return;
        String key = new String(data, KEY_OFFSET, 64, StandardCharsets.US_ASCII);
        if (!keyValid(key) || ownKey.equals(key)) return;
        if (command.equals(BYE)) {
            Device live = nearby.get(key);
            if (live != null && address.getHostAddress().equals(live.address()) && nearby.remove(key, live))
                changed.run();
            return;
        }
        String name = StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(data, NAME_OFFSET, size - NAME_OFFSET)).toString();
        boolean android = name.endsWith(ANDROID_SUFFIX) || DEFAULT_NAME.equals(name);
        if (name.endsWith(ANDROID_SUFFIX)) name = name.substring(0, name.length() - ANDROID_SUFFIX.length());
        if (name.isBlank() || name.length() > 48 || name.codePoints().anyMatch(Character::isISOControl)) return;
        if (nearby.size() >= 64 && !nearby.containsKey(key) && !paired(key)) return;
        var current = new Device(key, name, address.getHostAddress(), SystemClock.elapsedRealtime(), android);
        var old = nearby.put(key, current);
        if (old == null || !old.online() || !old.name().equals(name) || !old.address().equals(current.address()) ||
                old.android() != current.android())
            changed.run();
        if (command.equals(HELLO)) send(udp, announcement.reply(), address, message.getPort());
    }

    private static void send(DatagramSocket socket, byte[] data, InetAddress address, int port) throws Exception {
        socket.send(new DatagramPacket(data, data.length, address, port));
    }

    void announce(InetAddress peer) throws Exception {
        DatagramSocket udp = socket;
        if (udp == null) throw new java.io.IOException("기기 검색이 아직 준비되지 않았습니다.");
        send(udp, announcement.hello(), peer, PORT);
        send(udp, QUERY.getBytes(StandardCharsets.US_ASCII), peer, PORT);
    }

    @Override public void close() {
        closed = true;
    }
}
