package com.fw3.transfer.viewer;

import java.io.DataInputStream;
import java.io.IOException;
import java.io.InterruptedIOException;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.net.SocketTimeoutException;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.SecureRandom;
import java.util.Arrays;
import java.util.LinkedHashMap;
import java.util.Set;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicLong;
import java.util.function.BiConsumer;
import javax.crypto.Mac;
import javax.crypto.spec.SecretKeySpec;

final class RelayRoute {
    private static final byte[] VERSION = "FW3RLY01".getBytes(StandardCharsets.US_ASCII);
    private static final String ANY_PEER =
        "0000000000000000000000000000000000000000000000000000000000000000";
    private static final byte[] ZERO_ID = ANY_PEER.getBytes(StandardCharsets.US_ASCII);
    private static final byte[] DIRECT = "FW3TCP01".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] SIMULTANEOUS = "FW3TCP02".getBytes(StandardCharsets.US_ASCII);
    private static final int REQUEST_BYTES = 170, OFFER_BYTES = 50;
    private static final LinkedHashMap<String, Long> FAILED_PROBES = new LinkedHashMap<>();
    private static final AtomicLong NETWORK_GENERATION = new AtomicLong();
    private static final long ADDRESS_PREFERENCE_NANOS = TimeUnit.MINUTES.toNanos(1);
    private static final SecureRandom RANDOM = new SecureRandom();
    private final String host;
    private final int port;
    private final SecretKeySpec secret;
    private volatile PreferredAddress preferred;

    private record PreferredAddress(InetAddress address, long generation, long expires) {}

    private RelayRoute(String host, int port, SecretKeySpec secret) {
        this.host = host;
        this.port = port;
        this.secret = secret;
    }

    String host() { return host; }
    int port() { return port; }
    byte[] keyBytes() { return secret.getEncoded(); }
    boolean sameKey(RelayRoute other) { return secret.equals(other.secret); }
    boolean sameRoute(RelayRoute other) {
        return other != null && port == other.port && host.equalsIgnoreCase(other.host) && sameKey(other);
    }

    static RelayRoute parse(String host, int port, String encodedKey) {
        if (encodedKey == null || !encodedKey.matches("[a-fA-F0-9]{64}"))
            throw new IllegalArgumentException("중계 키는 16진수 64자리입니다.");
        byte[] key = new byte[32];
        try {
            for (int index = 0; index < key.length; index++)
                key[index] = (byte) Integer.parseInt(encodedKey.substring(index * 2, index * 2 + 2), 16);
            return fromKey(host, port, key);
        } finally { Arrays.fill(key, (byte) 0); }
    }

    static RelayRoute fromKey(String host, int port, byte[] key) {
        if (!RelayWebSocket.validEndpoint(host, port))
            throw new IllegalArgumentException("중계 서버 주소와 포트를 확인하세요.");
        int present = 0;
        for (byte value : key) present |= value;
        if (key.length != 32 || present == 0) throw new IllegalArgumentException("중계 키를 확인하세요.");
        return new RelayRoute(host, port, new SecretKeySpec(key, "HmacSHA256"));
    }

    record Match(Socket socket, String peer) {}

    @FunctionalInterface
    interface SocketOwner {
        void attach(Socket socket) throws IOException;
    }

    static void networkChanged() { NETWORK_GENERATION.incrementAndGet(); }

    private static void moveAddress(InetAddress[] addresses, int from, int to) {
        var selected = addresses[from];
        System.arraycopy(addresses, to, addresses, to + 1, from - to);
        addresses[to] = selected;
    }

    Socket connectLobby(int timeout, SocketOwner owner) throws IOException {
        boolean websocket = host.startsWith(RelayWebSocket.PREFIX);
        String hostname = websocket ? host.substring(RelayWebSocket.PREFIX.length()) : host;
        Socket socket = connectTcp(hostname, timeout, owner);
        return websocket ? RelayWebSocket.connect(hostname, socket, timeout, owner) : socket;
    }

    private Socket connectTcp(String hostname, int timeout, SocketOwner owner) throws IOException {
        long generation = NETWORK_GENERATION.get();
        var addresses = InetAddress.getAllByName(hostname);
        var last = preferred;
        if (last != null && last.generation() == generation && last.expires() - System.nanoTime() > 0) {
            for (int index = 1; index < addresses.length; ++index) {
                if (addresses[index].equals(last.address())) {
                    moveAddress(addresses, index, 0);
                    break;
                }
            }
        }
        // Try the other address family early if the first address fails.
        for (int index = 2; index < addresses.length && addresses[1].getClass() == addresses[0].getClass(); ++index) {
            if (addresses[index].getClass() != addresses[0].getClass()) {
                moveAddress(addresses, index, 1);
                break;
            }
        }
        long deadline = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(timeout);
        IOException failure = null;
        for (int index = 0; index < addresses.length; ++index) {
            if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException("연결을 닫았습니다.");
            int remaining = remaining(deadline);
            int candidates = addresses.length - index;
            int attempt = candidates == 1 ? remaining :
                Math.min(remaining, Math.min(1250, Math.max(250, remaining / candidates)));
            var socket = new Socket();
            boolean connected = false;
            try {
                owner.attach(socket);
                try { socket.setReuseAddress(true); }
                catch (IOException unsupported) { /* The direct listener is still available. */ }
                try {
                    socket.connect(new InetSocketAddress(addresses[index], port), attempt);
                    socket.setTcpNoDelay(true);
                    socket.setSoTimeout(timeout);
                    if (addresses.length > 1 && NETWORK_GENERATION.get() == generation)
                        preferred = new PreferredAddress(addresses[index], generation,
                            System.nanoTime() + ADDRESS_PREFERENCE_NANOS);
                    connected = true;
                    return socket;
                } catch (IOException unavailable) {
                    failure = unavailable;
                }
            } finally {
                if (!connected) try { socket.close(); } catch (IOException ignored) {}
            }
        }
        if (failure != null) throw failure;
        throw new IOException("중계 서버 주소를 찾을 수 없습니다.");
    }

    Socket pair(Socket socket, String local, String remote) throws Exception {
        Match paired = pair(socket, local, remote, false, 5000, (byte) 'R');
        if (paired == null) throw new IOException("상대 기기가 중계 서버에 접속해 있지 않습니다.");
        return paired.socket();
    }

    Socket waitForPeer(Socket socket, String local, String remote, int timeout) throws Exception {
        Match paired = pair(socket, local, remote, true, timeout, (byte) 'R');
        return paired == null ? null : paired.socket();
    }

    Socket pairFiles(Socket socket, String local, String remote, boolean waiting, int timeout) throws Exception {
        Match paired = pair(socket, local, remote, waiting, timeout, (byte) 'F');
        return paired == null ? null : paired.socket();
    }

    Match waitForFiles(Socket socket, String local, int timeout) throws Exception {
        return pair(socket, local, ANY_PEER, true, timeout, (byte) 'F');
    }

    void watchPresence(Socket socket, String local, Set<String> contacts, BiConsumer<String, Boolean> changed)
            throws Exception {
        socket.setKeepAlive(true);
        var input = new DataInputStream(socket.getInputStream());
        var output = socket.getOutputStream();
        byte[] challenge = new byte[32], nonce = new byte[32];
        input.readFully(challenge);
        RANDOM.nextBytes(nonce);
        byte[] request = ByteBuffer.allocate(REQUEST_BYTES).put(VERSION).put((byte)'W').put((byte)'P')
            .put(local.getBytes(StandardCharsets.US_ASCII)).put(ZERO_ID).put(nonce).array();
        var mac = Mac.getInstance("HmacSHA256");
        mac.init(secret);
        output.write(request);
        output.write(tag(mac, (byte)'C', challenge, request, new byte[0]));
        byte[] reply = authenticated(input, mac, (byte)'S', challenge, request, 65);
        if (reply[0] != 'W' || !MessageDigest.isEqual(ZERO_ID, Arrays.copyOfRange(reply, 1, reply.length)))
            throw new IOException("중계 서버의 접속 상태 응답이 올바르지 않습니다.");
        var list = ByteBuffer.allocate(2 + 64 * contacts.size()).putShort((short)contacts.size());
        for (String contact : contacts) list.put(contact.getBytes(StandardCharsets.US_ASCII));
        output.write(list.array());
        output.write(tag(mac, (byte)'L', challenge, request, list.array()));
        socket.setSoTimeout(0);
        long expected = 1;
        while (!socket.isClosed()) {
            var notice = ByteBuffer.wrap(authenticated(input, mac, (byte)'N', challenge, request, 73));
            long sequence = notice.getLong();
            byte state = notice.get();
            String id = new String(notice.array(), notice.position(), 64, StandardCharsets.US_ASCII);
            if (sequence != expected++ || (state != '+' && state != '-') || !contacts.contains(id))
                throw new IOException("중계 서버의 접속 상태 알림이 올바르지 않습니다.");
            changed.accept(id, state == '+');
        }
    }

    private Match pair(Socket socket, String local, String remote, boolean wait, int timeout, byte service)
            throws Exception {
        if (!local.matches("[0-9a-f]{64}") || !remote.matches("[0-9a-f]{64}") ||
                local.equals(ANY_PEER) || remote.equals(local) || (remote.equals(ANY_PEER) && !wait))
            throw new IOException("중계 연결에 사용할 기기 키가 올바르지 않습니다.");
        var input = new DataInputStream(socket.getInputStream());
        var output = socket.getOutputStream();
        byte[] challenge = new byte[32], nonce = new byte[32], peer = remote.getBytes(StandardCharsets.US_ASCII);
        boolean allowDirect = !host.startsWith(RelayWebSocket.PREFIX);
        try (ServerSocket listener = wait && allowDirect ? directListener(socket) : null) {
            input.readFully(challenge);
            RANDOM.nextBytes(nonce);
            boolean directEnabled = allowDirect && (wait ? listener != null : canProbe(remote));
            boolean simultaneous = socket.getReuseAddress();
            if (directEnabled) {
                byte[] capabilities = simultaneous ? SIMULTANEOUS : DIRECT;
                System.arraycopy(capabilities, 0, nonce, 0, capabilities.length);
                int candidate = wait ? listener.getLocalPort() : 0;
                nonce[DIRECT.length] = (byte)(candidate >> 8);
                nonce[DIRECT.length + 1] = (byte)candidate;
            }
            byte[] request = ByteBuffer.allocate(REQUEST_BYTES)
                .put(VERSION).put((byte) (wait ? 'W' : 'D')).put(service).put(local.getBytes(StandardCharsets.US_ASCII))
                .put(peer).put(nonce).array();
            var mac = Mac.getInstance("HmacSHA256");
            mac.init(secret);
            output.write(request);
            output.write(tag(mac, (byte)'C', challenge, request, new byte[0]));

            byte[] reply = authenticated(input, mac, (byte)'S', challenge, request, 65);
            if (wait && reply[0] == 'W' && MessageDigest.isEqual(ZERO_ID, Arrays.copyOfRange(reply, 1, reply.length))) {
                socket.setSoTimeout(timeout);
                reply = authenticated(input, mac, (byte)'S', challenge, request, 65);
            }
            byte[] announcedPeer = Arrays.copyOfRange(reply, 1, reply.length);
            String identity = new String(announcedPeer, StandardCharsets.US_ASCII);
            boolean matched = identity.matches("[0-9a-f]{64}") && !identity.equals(local) &&
                !identity.equals(ANY_PEER) && (remote.equals(ANY_PEER) || MessageDigest.isEqual(peer, announcedPeer));
            if (reply[0] == 'P' && matched) {
                socket.setSoTimeout(8000);
                return new Match(socket, identity);
            }
            for (int attempt = 0; reply[0] == 'T' && directEnabled && matched &&
                    attempt < (simultaneous ? 2 : 1); ++attempt) {
                socket.setSoTimeout(4000);
                byte[] offer = authenticated(input, mac, (byte)'O', challenge, request, OFFER_BYTES);
                Socket candidate = directProbe(listener, offer, socket, wait, attempt != 0);
                try {
                    byte[] vote = ByteBuffer.allocate(33).put((byte)(candidate == null ? 'N' : 'Y'))
                        .put(offer, 18, 32).array();
                    output.write(vote);
                    output.write(tag(mac, (byte)'V', challenge, request, vote));
                    reply = authenticated(input, mac, (byte)'S', challenge, request, 65);
                    if (!MessageDigest.isEqual(announcedPeer, Arrays.copyOfRange(reply, 1, reply.length)))
                        throw new IOException("직접 연결 결과에 다른 기기가 포함되어 있습니다.");
                    if (reply[0] == 'D' && candidate != null) {
                        candidate.setSoTimeout(8000);
                        socket.close();
                        Socket paired = candidate;
                        candidate = null;
                        return new Match(paired, identity);
                    }
                    if (reply[0] == 'T') continue;
                    if (reply[0] != 'P') throw new IOException("직접 연결 결과가 올바르지 않습니다.");
                    if (!wait) rememberFailure(remote);
                    socket.setSoTimeout(8000);
                    return new Match(socket, identity);
                } finally { if (candidate != null) candidate.close(); }
            }
            if ((reply[0] == 'U' || reply[0] == 'B' || reply[0] == 'E') &&
                    MessageDigest.isEqual(ZERO_ID, announcedPeer)) return null;
            throw new IOException("중계 서버에서 올바르지 않은 기기 정보를 보냈습니다.");
        }
    }

    private static ServerSocket directListener(Socket lobby) {
        ServerSocket listener = null;
        try {
            listener = new ServerSocket();
            listener.bind(new InetSocketAddress(lobby.getLocalAddress(), 0), 4);
            return listener;
        } catch (IOException failure) {
            try { if (listener != null) listener.close(); }
            catch (IOException ignored) {}
            return null;
        }
    }

    private static Socket directProbe(ServerSocket listener, byte[] offer, Socket lobby, boolean waiting,
                                      boolean simultaneous) throws Exception {
        var mac = Mac.getInstance("HmacSHA256");
        mac.init(new SecretKeySpec(Arrays.copyOfRange(offer, 18, OFFER_BYTES), "HmacSHA256"));
        byte[] zeros = new byte[32], blank = new byte[REQUEST_BYTES];
        byte[] dialTag = tag(mac, (byte)'D', zeros, blank, new byte[0]);
        byte[] waitTag = tag(mac, (byte)'W', zeros, blank, new byte[0]);
        long deadline = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(simultaneous ? 1600 : 700);
        try {
            if (!waiting || simultaneous) {
                int port = (Byte.toUnsignedInt(offer[16]) << 8) | Byte.toUnsignedInt(offer[17]);
                var address = InetAddress.getByAddress(Arrays.copyOf(offer, 16));
                if (port < 1024 || address.isAnyLocalAddress() || address.isMulticastAddress() ||
                        address.isLinkLocalAddress() || (address.isLoopbackAddress() && !lobby.getInetAddress().isLoopbackAddress())) return null;
                var socket = new Socket();
                boolean paired = false;
                try {
                    if (simultaneous) {
                        socket.setReuseAddress(true);
                        socket.bind(new InetSocketAddress(lobby.getLocalAddress(), lobby.getLocalPort()));
                    }
                    socket.connect(new InetSocketAddress(address, port), remaining(deadline));
                    socket.setTcpNoDelay(true);
                    if (!waiting) socket.getOutputStream().write(dialTag);
                    socket.setSoTimeout(remaining(deadline));
                    byte[] response = new byte[32];
                    new DataInputStream(socket.getInputStream()).readFully(response);
                    if (!MessageDigest.isEqual(waiting ? dialTag : waitTag, response)) return null;
                    if (waiting) socket.getOutputStream().write(waitTag);
                    paired = true;
                    return paired ? socket : null;
                } finally { if (!paired) socket.close(); }
            }
            while (System.nanoTime() < deadline) {
                listener.setSoTimeout(remaining(deadline));
                Socket socket = listener.accept();
                boolean paired = false;
                try {
                    socket.setTcpNoDelay(true);
                    socket.setSoTimeout(Math.min(250, remaining(deadline)));
                    byte[] greeting = new byte[32];
                    new DataInputStream(socket.getInputStream()).readFully(greeting);
                    if (!MessageDigest.isEqual(dialTag, greeting)) continue;
                    socket.getOutputStream().write(waitTag);
                    paired = true;
                    return socket;
                } catch (IOException ignored) {
                    // A different incoming connection must not consume the rendezvous.
                } finally { if (!paired) socket.close(); }
            }
        } catch (IOException unavailable) {
            return null;
        }
        return null;
    }

    private static int remaining(long deadline) throws SocketTimeoutException {
        long nanos = deadline - System.nanoTime();
        if (nanos <= 0) throw new SocketTimeoutException();
        return (int)Math.max(1, TimeUnit.NANOSECONDS.toMillis(nanos));
    }

    private static synchronized boolean canProbe(String peer) {
        long now = System.nanoTime();
        FAILED_PROBES.entrySet().removeIf(item -> item.getValue() - now <= 0);
        return !FAILED_PROBES.containsKey(peer);
    }

    private static synchronized void rememberFailure(String peer) {
        if (FAILED_PROBES.size() >= 64) FAILED_PROBES.remove(FAILED_PROBES.keySet().iterator().next());
        FAILED_PROBES.put(peer, System.nanoTime() + TimeUnit.SECONDS.toNanos(30));
    }

    private static byte[] tag(Mac mac, byte domain, byte[] challenge, byte[] request, byte[] payload) {
        mac.update(domain);
        mac.update(challenge);
        mac.update(request);
        return mac.doFinal(payload);
    }

    private static byte[] authenticated(DataInputStream input, Mac mac, byte domain, byte[] challenge,
                                        byte[] request, int length) throws IOException {
        byte[] reply = new byte[length], actual = new byte[32];
        input.readFully(reply);
        input.readFully(actual);
        if (!MessageDigest.isEqual(tag(mac, domain, challenge, request, reply), actual))
            throw new IOException("중계 서버의 응답을 인증할 수 없습니다.");
        return reply;
    }
}
