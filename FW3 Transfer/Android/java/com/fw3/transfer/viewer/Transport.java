package com.fw3.transfer.viewer;

import android.os.ParcelFileDescriptor;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.system.Os;
import android.system.OsConstants;
import android.system.StructPollfd;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.math.BigInteger;
import java.net.Inet4Address;
import java.net.Inet6Address;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.InterfaceAddress;
import java.net.NetworkInterface;
import java.net.NoRouteToHostException;
import java.net.Socket;
import java.nio.ByteBuffer;
import java.security.AlgorithmParameters;
import java.security.KeyFactory;
import java.security.KeyPairGenerator;
import java.security.KeyStore;
import java.security.MessageDigest;
import java.security.SecureRandom;
import java.security.Signature;
import java.security.cert.X509Certificate;
import java.security.interfaces.ECPublicKey;
import java.security.spec.ECGenParameterSpec;
import java.security.spec.ECParameterSpec;
import java.security.spec.ECPoint;
import java.security.spec.ECPublicKeySpec;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.CompletableFuture;
import javax.net.ssl.SSLContext;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.TrustManager;
import javax.net.ssl.X509TrustManager;

final class Transport {
    private static final String ALIAS = "FW3 Viewer device";
    private static final String HOST_TLS_ALIAS = "FW3 Android host TLS";
    private static final byte[] PREFIX = {'E', 'C', 'S', '1', 32, 0, 0, 0};
    private static final SecureRandom RANDOM = new SecureRandom();
    private final KeyStore.PrivateKeyEntry identity;
    private volatile Socket connection;
    private volatile Socket directSocket;
    private volatile VideoDatagrams videoDatagrams;
    private Socket underlyingSocket;
    private CompletableFuture<Boolean> fileApprovalDecision;
    private volatile boolean cancelled;
    private record Streams(InputStream input, OutputStream output) {}
    private volatile Streams streams;
    private static final byte[] EMPTY = new byte[0];
    private volatile String connectionPath = "LAN";
    private WifiDirectLink.Route wifiDirectRoute;
    String connectionPath() { return connectionPath; }
    boolean isWifiDirect() { return "Direct 접속".equals(connectionPath); }
    private static native int socketRoundTripMillis(int fd);
    int directRoundTripMillis() {
        Socket socket = directSocket;
        if (socket == null || socket.isClosed()) return -1;
        try (var fd = android.os.ParcelFileDescriptor.fromSocket(socket)) {
            return socketRoundTripMillis(fd.getFd());
        } catch (java.io.IOException | RuntimeException unavailable) { return -1; }
    }
    void setWifiDirectRoute(WifiDirectLink.Route route) { wifiDirectRoute = route; }
    void markWifiDirect() { connectionPath = "Direct 접속"; }
    private void relayPath(boolean direct) { connectionPath = direct ? "직접 연결" : "중계"; }
    private byte[] binding = EMPTY;
    private boolean fileWriteFinished;

    Transport(KeyStore.PrivateKeyEntry identity) { this.identity = identity; }

    static KeyStore.PrivateKeyEntry identity() throws Exception {
        return loadIdentity(ALIAS, KeyProperties.DIGEST_SHA256);
    }

    static KeyStore.PrivateKeyEntry hostTlsIdentity() throws Exception {
        // TLS signs a digest supplied by the TLS provider. Device proofs use SHA-256 internally.
        return loadIdentity(HOST_TLS_ALIAS, KeyProperties.DIGEST_NONE, KeyProperties.DIGEST_SHA256,
            KeyProperties.DIGEST_SHA384, KeyProperties.DIGEST_SHA512);
    }

    private static synchronized KeyStore.PrivateKeyEntry loadIdentity(String alias, String... digests) throws Exception {
        KeyStore store = KeyStore.getInstance("AndroidKeyStore");
        store.load(null);
        if (!store.containsAlias(alias)) {
            KeyPairGenerator generator = KeyPairGenerator.getInstance("EC", "AndroidKeyStore");
            generator.initialize(new KeyGenParameterSpec.Builder(alias, KeyProperties.PURPOSE_SIGN)
                .setAlgorithmParameterSpec(new ECGenParameterSpec("secp256r1"))
                .setDigests(digests).build());
            generator.generateKeyPair();
        }
        return (KeyStore.PrivateKeyEntry) store.getEntry(alias, null);
    }

    static InetAddress lanAddress(String host) throws Exception {
        if (!host.matches("[0-9]{1,3}(\\.[0-9]{1,3}){3}"))
            throw new IllegalArgumentException("PC의 IPv4 주소를 입력하세요.");
        InetAddress address = InetAddress.getByName(host);
        if (!address.isSiteLocalAddress() && !address.isLinkLocalAddress())
            throw new IllegalArgumentException("사내망의 IPv4 주소를 입력하세요.");
        return address;
    }

    void replaceSocket(Socket socket) throws IOException { attachSocket(socket, null); }

    private void attachSocket(Socket socket, Socket underlying) throws IOException {
        synchronized (this) {
            if (!cancelled) {
                streams = null;
                directSocket = null;
                binding = EMPTY;
                fileWriteFinished = false;
                connection = socket;
                underlyingSocket = underlying;
                return;
            }
        }
        abortSocket(new DetachedSocket(socket, underlying, false));
        throw new IOException("연결을 닫았습니다.");
    }

    void open(InetAddress address, int port, RelayRoute fallback, String peer) throws Exception {
        Socket plain = new Socket();
        replaceSocket(plain);
        long started = android.os.SystemClock.elapsedRealtimeNanos();
        try { plain.connect(new InetSocketAddress(address, port), fallback == null ? 5000 : 1200); }
        catch (java.net.ConnectException | java.net.SocketTimeoutException | java.net.NoRouteToHostException failure) {
            if (cancelled) throw failure;
            DeviceService.lanConnectionFailed(peer, address, started);
            if (fallback == null) throw failure;
            plain.close();
            openRelay(fallback, peer);
            return;
        }
        plain.setTcpNoDelay(true);
        plain.setSoTimeout(8000);
        openTls(plain, address.getHostAddress(), port);
        connectionPath = usesWifiDirect(plain, address) ? "Direct 접속" : "LAN";
    }

    private static NetworkInterface directAdapter(WifiDirectLink.Route route) throws IOException {
        var adapter = route.interfaceName() == null ? null : NetworkInterface.getByName(route.interfaceName());
        if (adapter == null || !adapter.isUp()) throw new NoRouteToHostException("Wi-Fi Direct 인터페이스가 없습니다.");
        return adapter;
    }

    private static Inet4Address directIpv4Source(List<InterfaceAddress> addresses, Inet4Address peer) {
        var remote = peer.getAddress();
        Inet4Address only = null, best = null;
        int count = 0, bestPrefix = 0;
        for (var entry : addresses) {
            if (!(entry.getAddress() instanceof Inet4Address local) || local.isAnyLocalAddress()) continue;
            only = local;
            ++count;
            int prefix = entry.getNetworkPrefixLength();
            if (prefix <= bestPrefix || prefix > 32) continue;
            var bytes = local.getAddress();
            int difference = 0;
            for (int index = 0; index < bytes.length; ++index) {
                difference = (difference << 8) | ((bytes[index] ^ remote[index]) & 0xff);
            }
            if (difference >>> (32 - prefix) != 0) continue;
            best = local;
            bestPrefix = prefix;
        }
        // Some point-to-point interfaces use a host route and a single /32 address.
        return best != null ? best : count == 1 ? only : null;
    }

    static void connectWifiDirect(Socket socket, WifiDirectLink.Route route, int port) throws IOException {
        if (!(route.address() instanceof Inet4Address peer)) throw new NoRouteToHostException("Wi-Fi Direct 주소가 준비되지 않았습니다.");
        var local = directIpv4Source(directAdapter(route).getInterfaceAddresses(), peer);
        if (local == null) throw new NoRouteToHostException("Wi-Fi Direct 주소가 준비되지 않았습니다.");
        socket.bind(new InetSocketAddress(local, 0));
        socket.connect(new InetSocketAddress(peer, port), 1800);
    }

    static final class RouteUnavailable extends IOException {
        RouteUnavailable(String message) { super(message); }
        RouteUnavailable(String message, IOException cause) { super(message, cause); }
    }

    void openWifiDirect(WifiDirectLink.Route route, Inet6Address linkLocal, int port) throws Exception {
        if (linkLocal != null) {
            try {
                openWifiDirectSocket(route, linkLocal, port);
                return;
            } catch (RouteUnavailable failure) {
                if (cancelled) throw failure;
            }
        }
        openWifiDirectSocket(route, null, port);
    }

    private void openWifiDirectSocket(WifiDirectLink.Route route, Inet6Address linkLocal, int port) throws Exception {
        var socket = new Socket();
        replaceSocket(socket);
        boolean ready = false;
        try {
            InetAddress destination;
            try {
                if (linkLocal == null) {
                    destination = route.address();
                    connectWifiDirect(socket, route, port);
                } else {
                    var adapter = directAdapter(route);
                    destination = Inet6Address.getByAddress(null, linkLocal.getAddress(), adapter);
                    InetAddress local = null;
                    for (var addresses = adapter.getInetAddresses(); addresses.hasMoreElements();) {
                        var address = addresses.nextElement();
                        if (address instanceof Inet6Address && address.isLinkLocalAddress()) {
                            local = Inet6Address.getByAddress(null, address.getAddress(), adapter);
                            break;
                        }
                    }
                    if (local == null) throw new NoRouteToHostException("Wi-Fi Direct IPv6 주소가 준비되지 않았습니다.");
                    socket.bind(new InetSocketAddress(local, 0));
                    socket.connect(new InetSocketAddress(destination, port), 3000);
                }
            } catch (IOException failure) {
                throw new RouteUnavailable("Wi-Fi Direct로 PC에 연결하지 못했습니다.", failure);
            }
            try {
                socket.setTcpNoDelay(true);
                openTls(socket, destination.getHostAddress(), port, true);
                ready = true;
            } catch (java.net.SocketTimeoutException | java.net.SocketException failure) {
                throw new RouteUnavailable("Wi-Fi Direct에서 PC의 원격 서비스가 응답하지 않습니다.", failure);
            }
        } finally {
            if (!ready) discardWifiDirectAttempt(socket);
        }
    }

    private void discardWifiDirectAttempt(Socket plain) {
        final DetachedSocket detached;
        synchronized (this) {
            if (connection != plain && underlyingSocket != plain) return;
            detached = new DetachedSocket(connection, underlyingSocket, false);
            connection = underlyingSocket = null;
        }
        abortSocket(detached);
    }

    void openPreferred(InetAddress address, int port, RelayRoute fallback, String peer) throws Exception {
        var route = wifiDirectRoute;
        if (route != null) {
            try {
                openWifiDirect(route, null, port);
                return;
            } catch (RouteUnavailable failure) {
                if (cancelled || (address == null && fallback == null)) throw failure;
            }
        }
        if (address != null) open(address, port, fallback, peer);
        else if (fallback != null) openRelay(fallback, peer);
        else throw new java.net.NoRouteToHostException("PC에 연결할 주소가 없습니다.");
    }

    private boolean usesWifiDirect(Socket socket, InetAddress destination) {
        var route = wifiDirectRoute;
        if (route == null || route.interfaceName() == null || !route.address().equals(destination)) return false;
        try {
            var adapter = NetworkInterface.getByInetAddress(socket.getLocalAddress());
            return adapter != null && route.interfaceName().equals(adapter.getName());
        } catch (java.net.SocketException unavailable) { return false; }
    }

    void openRelay(RelayRoute route, String peer) throws Exception {
        Socket plain = route.connectLobby(5000, this::replaceSocket);
        Socket paired = route.pair(plain, hex(hash(publicKey())), peer);
        relayPath(paired != plain);
        replaceSocket(paired);
        openTls(paired, route.host(), route.port());
    }

    void openEnrollment(InetAddress address, int port) throws Exception {
        var socket = new Socket();
        replaceSocket(socket);
        socket.connect(new InetSocketAddress(address, port), 4000);
        socket.setTcpNoDelay(true);
        openTls(socket, address.getHostAddress(), port);
    }

    void openFileRelay(RelayRoute route, String peer, Socket established, boolean incoming,
                       boolean establishedDirect) throws Exception {
        Socket plain = established;
        if (plain != null) {
            relayPath(establishedDirect);
            replaceSocket(plain);
        } else {
            String local = hex(hash(publicKey()));
            for (int attempt = 0; ; ++attempt) {
                plain = route.connectLobby(5000, this::replaceSocket);
                Socket paired = route.pairFiles(plain, local, peer, incoming, 6000);
                if (paired != null) {
                    relayPath(plain != paired);
                    plain = paired;
                    replaceSocket(paired);
                    break;
                }
                plain.close();
                if (incoming || attempt == 4)
                    throw new java.net.ConnectException("상대 기기가 중계 서버에서 파일 전송을 준비하지 않았습니다.");
                // The peer may still be closing the previous transfer phase before registering its next socket.
                Thread.sleep(250);
            }
        }
        if (incoming) {
            var tls = (SSLSocket) RemoteHost.tls(hostTlsIdentity()).getSocketFactory()
                .createSocket(plain, relayTlsHost(route.host()), route.port(), true);
            acceptHostSocket(tls, plain);
        } else openTls(plain, route.host(), route.port());
    }

    private void openTls(Socket plain, String host, int port) throws Exception {
        openTls(plain, host, port, false);
    }

    private void openTls(Socket plain, String host, int port, boolean direct) throws Exception {
        plain.setSoTimeout(direct ? 3000 : 8000);
        SSLContext context = SSLContext.getInstance("TLS");
        // The desktop uses a temporary self-signed certificate. Native FW3 authentication
        // verifies the pinned host key and the signature over this certificate's SHA-256.
        context.init(null, new TrustManager[]{new X509TrustManager() {
            public X509Certificate[] getAcceptedIssuers() { return new X509Certificate[0]; }
            public void checkClientTrusted(X509Certificate[] chain, String type)
                throws java.security.cert.CertificateException {
                throw new java.security.cert.CertificateException("Unexpected client certificate");
            }
            public void checkServerTrusted(X509Certificate[] chain, String type)
                throws java.security.cert.CertificateException {
                if (chain == null || chain.length != 1)
                    throw new java.security.cert.CertificateException("Expected FW3 host certificate");
                chain[0].checkValidity();
                try { chain[0].verify(chain[0].getPublicKey()); }
                catch (Exception error) { throw new java.security.cert.CertificateException(error); }
            }
        }}, RANDOM);
        SSLSocket tls = (SSLSocket) context.getSocketFactory().createSocket(
            plain, relayTlsHost(host), port, true);
        attachSocket(tls, plain);
        tls.setEnabledProtocols(new String[]{"TLSv1.2"});
        tls.startHandshake();
        if (direct) tls.setSoTimeout(8000);
        publishStreams(tls, hash(tls.getSession().getPeerCertificates()[0].getEncoded()), direct ? plain : null);
    }

    static String relayTlsHost(String host) {
        return host.startsWith(RelayWebSocket.PREFIX) ? host.substring(RelayWebSocket.PREFIX.length()) : host;
    }

    void close() {
        final var detached = detachSocket();
        if (detached != null) abortSocket(detached);
    }

    private static void abortSocket(DetachedSocket detached) {
        if (!(detached.socket() instanceof SSLSocket)) {
            closeSocket(detached.socket());
            return;
        }
        // Interrupt pending I/O without freeing the socket descriptor out from under TLS.
        new Thread(() -> {
            final var underlying = detached.underlying();
            if (underlying != null) {
                try { underlying.shutdownInput(); } catch (IOException ignored) {}
                try { underlying.shutdownOutput(); } catch (IOException ignored) {}
            }
            closeConnectedSocket(detached);
        }, "FW3 socket close").start();
    }

    private record DetachedSocket(Socket socket, Socket underlying, boolean fileWriteFinished) {}

    private DetachedSocket detachSocket() {
        final DetachedSocket detached;
        final CompletableFuture<Boolean> decision;
        synchronized (this) {
            cancelled = true;
            var video = videoDatagrams;
            videoDatagrams = null;
            if (video != null) video.close();
            detached = connection == null ? null : new DetachedSocket(connection, underlyingSocket, fileWriteFinished);
            streams = null;
            binding = EMPTY;
            connection = directSocket = underlyingSocket = null;
            decision = fileApprovalDecision;
            fileApprovalDecision = null;
        }
        if (decision != null) decision.complete(false);
        return detached;
    }

    private static void closeSocket(Socket socket) {
        try { socket.close(); } catch (IOException ignored) {}
    }

    private static void closeConnectedSocket(DetachedSocket detached) {
        try { closeSocket(detached.socket()); }
        finally { if (detached.underlying() != null) closeSocket(detached.underlying()); }
    }

    private Socket connectedSocket() throws IOException {
        var socket = connection;
        if (socket == null) throw new IOException("연결을 닫았습니다.");
        return socket;
    }

    void sessionStarted() throws Exception { connectedSocket().setSoTimeout(20000); }
    void gameStarting() throws Exception { connectedSocket().setSoTimeout(40000); }
    void useFileSocket(Socket socket) throws Exception {
        replaceSocket(socket);
        socket.setTcpNoDelay(true);
        socket.setSoTimeout(8000);
    }
    void acceptHostSocket(SSLSocket socket, Socket underlying) throws Exception {
        attachSocket(socket, underlying);
        socket.setUseClientMode(false);
        socket.setEnabledProtocols(new String[]{"TLSv1.2"});
        socket.setSoTimeout(8000);
        socket.setTcpNoDelay(true);
        socket.startHandshake();
        publishStreams(socket, hash(socket.getSession().getLocalCertificates()[0].getEncoded()), null);
    }
    void openFileStreams() throws Exception {
        publishStreams(connectedSocket(), EMPTY, null);
    }

    private void publishStreams(Socket socket, byte[] channelBinding, Socket direct) throws IOException {
        var opened = new Streams(socket.getInputStream(), socket.getOutputStream());
        synchronized (this) {
            if (connection != socket) throw new IOException("연결을 닫았습니다.");
            binding = channelBinding;
            directSocket = direct;
            if (direct != null) markWifiDirect();
            streams = opened;
        }
    }

    private Streams connectedStreams() throws IOException {
        var current = streams;
        if (current == null) throw new IOException("연결이 준비되지 않았거나 종료되었습니다.");
        return current;
    }
    boolean awaitFileApproval(CompletableFuture<Boolean> decision, int timeoutMillis) throws Exception {
        final Socket socket;
        synchronized (this) {
            socket = underlyingSocket != null ? underlyingSocket : connection;
            if (socket == null || socket.isClosed()) throw new IOException("파일 전송 연결이 종료되었습니다.");
            if (fileApprovalDecision != null) throw new IOException("파일 수신 승인이 이미 진행 중입니다.");
            fileApprovalDecision = decision;
        }
        try (var sender = ParcelFileDescriptor.fromSocket(socket)) {
            var signal = ParcelFileDescriptor.createPipe();
            try (var readEnd = signal[0]; var writeEnd = signal[1]) {
                decision.whenComplete((value, error) -> {
                    try { writeEnd.close(); } catch (IOException ignored) {}
                });
                var peer = new StructPollfd();
                peer.fd = sender.getFileDescriptor();
                // The sender waits for the approval reply before writing any more data.
                peer.events = (short) OsConstants.POLLIN;
                var wake = new StructPollfd();
                wake.fd = readEnd.getFileDescriptor();
                wake.events = (short) OsConstants.POLLIN;
                if (Os.poll(new StructPollfd[]{peer, wake}, timeoutMillis) == 0) return false;
                if (peer.revents != 0) throw new IOException("파일 전송 연결이 종료되었습니다.");
                return !cancelled && decision.getNow(false);
            }
        } finally {
            synchronized (this) {
                if (fileApprovalDecision == decision) fileApprovalDecision = null;
            }
            decision.complete(false);
        }
    }
    void fileTimeout(int milliseconds) throws Exception { connectedSocket().setSoTimeout(milliseconds); }
    void finishFileWrite() throws IOException {
        var socket = connectedSocket();
        if (!(socket instanceof SSLSocket)) socket.shutdownOutput();
        synchronized (this) {
            if (connection != socket) throw new IOException("연결을 닫았습니다.");
            fileWriteFinished = true;
        }
    }
    int readFileCommand() throws Exception { return connectedStreams().input().read(); }
    void writeFileCommand(int command) throws Exception { connectedStreams().output().write(command); }
    void closeFileSocket() {
        final var detached = detachSocket();
        if (detached == null) return;
        if (detached.fileWriteFinished()) closeConnectedSocket(detached);
        else abortSocket(detached);
    }
    byte[] binding() { return binding; }
    static byte[] nonce() { byte[] result = new byte[16]; RANDOM.nextBytes(result); return result; }
    static byte[] hash(byte[] bytes) throws Exception { return MessageDigest.getInstance("SHA-256").digest(bytes); }
    static byte[] hash(ByteBuffer[] fields) throws Exception {
        var digest = MessageDigest.getInstance("SHA-256");
        updateBuffers(digest::update, fields);
        return digest.digest();
    }
    private FileTransfer fileTransfer;
    void observeFileTransfer(FileTransfer transfer) { fileTransfer = transfer; }

    int read(byte[] data, int offset, int size) throws Exception {
        for (;;) {
            try { return connectedStreams().input().read(data, offset, size); }
            catch (java.net.SocketTimeoutException timeout) {
                if (fileTransfer == null || !fileTransfer.isPaused()) throw timeout;
                fileTransfer.checkpoint();
            }
        }
    }
    void write(byte[] data, int size) throws IOException { connectedStreams().output().write(data, 0, size); }

    private byte[] readVideoOffer(int size) throws IOException {
        byte[] data = new byte[size];
        var input = connectedStreams().input();
        for (int offset = 0; offset < size;) {
            int count = input.read(data, offset, size - offset);
            if (count < 0) throw new IOException("Video negotiation closed");
            offset += count;
        }
        return data;
    }

    private synchronized void installVideoDatagrams(Socket control, VideoDatagrams lane) throws IOException {
        if (connection != control) throw new IOException("Video connection closed");
        videoDatagrams = lane;
    }

    boolean configureVideoClient() throws IOException {
        byte[] offer = readVideoOffer(34);
        int port = (offer[0] & 255) | (offer[1] & 255) << 8;
        byte[] key = Arrays.copyOfRange(offer, 2, offer.length);
        var control = connectedSocket();
        VideoDatagrams lane = null;
        try {
            if (port != 0) {
                lane = new VideoDatagrams(control.getLocalAddress(), 0, key);
                if (!lane.announce(control.getInetAddress(), port)) {
                    lane.close();
                    lane = null;
                }
            }
        } catch (IOException | java.security.GeneralSecurityException unavailable) {
            if (lane != null) lane.close();
            lane = null;
        } finally {
            Arrays.fill(key, (byte) 0);
            Arrays.fill(offer, (byte) 0);
        }
        try {
            var output = connectedStreams().output();
            output.write(lane != null ? 1 : 0);
            boolean enabled = false;
            if (readVideoOffer(1)[0] == 1 && lane != null) {
                try { enabled = lane.confirm(); }
                catch (IOException | java.security.GeneralSecurityException unavailable) { enabled = false; }
            }
            output.write(enabled ? 1 : 0);
            if (!enabled) return false;
            installVideoDatagrams(control, lane);
            lane = null;
            return true;
        } finally {
            if (lane != null) lane.close();
        }
    }

    void configureVideoHost(boolean local) throws IOException {
        var control = connectedSocket();
        byte[] offer = new byte[34], key = new byte[32];
        VideoDatagrams lane = null;
        if (local) {
            RANDOM.nextBytes(key);
            try {
                lane = new VideoDatagrams(control.getLocalAddress(), control.getLocalPort(), key);
                int port = lane.port();
                offer[0] = (byte) port;
                offer[1] = (byte) (port >>> 8);
                System.arraycopy(key, 0, offer, 2, key.length);
            } catch (IOException | java.security.GeneralSecurityException unavailable) {
                if (lane != null) lane.close();
                lane = null;
            } finally {
                Arrays.fill(key, (byte) 0);
            }
        }
        try {
            var output = connectedStreams().output();
            output.write(offer);
            Arrays.fill(offer, (byte) 0);
            boolean enabled = false;
            if (readVideoOffer(1)[0] == 1 && lane != null) {
                try { enabled = lane.accept(); }
                catch (IOException | java.security.GeneralSecurityException unavailable) { enabled = false; }
            }
            output.write(enabled ? 1 : 0);
            enabled = readVideoOffer(1)[0] == 1 && enabled;
            if (enabled) {
                installVideoDatagrams(control, lane);
                lane = null;
            }
        } finally {
            Arrays.fill(offer, (byte) 0);
            if (lane != null) lane.close();
        }
    }

    int readVideoDatagram(ByteBuffer destination, int timeout) throws Exception {
        var lane = videoDatagrams;
        if (lane == null) throw new IOException("Video connection closed");
        return lane.read(destination, timeout);
    }

    void requestVideoRecovery(long sequence) throws Exception {
        var lane = videoDatagrams;
        if (lane != null) lane.request(sequence);
    }

    void requestVideoRepair(long sequence, int index) throws Exception {
        var lane = videoDatagrams;
        if (lane != null) lane.repair(sequence, index);
    }

    boolean videoNeedsKeyFrame() throws Exception {
        var lane = videoDatagrams;
        return lane != null && lane.needsKeyFrame();
    }

    void videoCheckpoint() throws Exception {
        var lane = videoDatagrams;
        if (lane != null) lane.checkpoint();
    }

    int videoEncoderWaitMicros() {
        var lane = videoDatagrams;
        return lane == null ? 20000 : lane.encoderWaitMicros();
    }

    boolean sendVideoDatagram(byte[] packet, int length, boolean keyFrame) throws Exception {
        var lane = videoDatagrams;
        if (lane == null) return false;
        lane.sendFrame(packet, 5, length - 5, keyFrame);
        return true;
    }

    static byte[] publicKey(KeyStore.PrivateKeyEntry identity) {
        ECPublicKey key = (ECPublicKey) identity.getCertificate().getPublicKey();
        byte[] result = Arrays.copyOf(PREFIX, 72);
        fixed(key.getW().getAffineX().toByteArray(), result, 8);
        fixed(key.getW().getAffineY().toByteArray(), result, 40);
        return result;
    }
    byte[] publicKey() { return publicKey(identity); }

    byte[] sign(byte[] transcript) throws Exception {
        var signer = signer();
        signer.update(transcript);
        return rawSignature(signer);
    }

    byte[] sign(ByteBuffer[] transcript) throws Exception {
        var signer = signer();
        updateBuffers(signer::update, transcript);
        return rawSignature(signer);
    }

    private Signature signer() throws Exception {
        Signature signer = Signature.getInstance("SHA256withECDSA");
        signer.initSign(identity.getPrivateKey());
        return signer;
    }

    @FunctionalInterface
    private interface BufferUpdate { void update(ByteBuffer buffer) throws Exception; }

    private static void updateBuffers(BufferUpdate target, ByteBuffer[] fields) throws Exception {
        final int limit = 128 * 1024;
        for (ByteBuffer field : fields) {
            if (field == null) continue;
            int end = field.limit();
            while (field.remaining() > limit) {
                field.limit(field.position() + limit);
                target.update(field);
                field.limit(end);
            }
            target.update(field);
        }
    }

    private static byte[] rawSignature(Signature signer) throws Exception {
        byte[] der = signer.sign();
        if (der.length < 8 || der[0] != 0x30 || der[2] != 2) throw new java.security.SignatureException();
        int rLength = der[3] & 0xff;
        int s = 4 + rLength;
        if (s + 2 >= der.length || der[s] != 2 || s + 2 + (der[s+1] & 0xff) != der.length)
            throw new java.security.SignatureException();
        byte[] result = new byte[64];
        fixed(Arrays.copyOfRange(der, 4, s), result, 0);
        fixed(Arrays.copyOfRange(der, s + 2, der.length), result, 32);
        return result;
    }

    static boolean verify(byte[] key, byte[] transcript, byte[] raw) throws Exception {
        if (raw.length != 64) return false;
        var verifier = verifier(key);
        if (verifier == null) return false;
        verifier.update(transcript);
        return verifyRaw(verifier, raw);
    }

    static boolean verify(byte[] key, ByteBuffer[] transcript, byte[] raw) throws Exception {
        if (raw.length != 64) return false;
        var verifier = verifier(key);
        if (verifier == null) return false;
        updateBuffers(verifier::update, transcript);
        return verifyRaw(verifier, raw);
    }

    private static Signature verifier(byte[] key) throws Exception {
        if (key.length != 72 || !Arrays.equals(PREFIX, Arrays.copyOf(key, 8))) return null;
        AlgorithmParameters curve = AlgorithmParameters.getInstance("EC");
        curve.init(new ECGenParameterSpec("secp256r1"));
        ECPoint publicPoint = new ECPoint(integer(key, 8), integer(key, 40));
        ECPublicKeySpec spec = new ECPublicKeySpec(publicPoint, curve.getParameterSpec(ECParameterSpec.class));
        Signature verifier = Signature.getInstance("SHA256withECDSA");
        verifier.initVerify(KeyFactory.getInstance("EC").generatePublic(spec));
        return verifier;
    }

    private static boolean verifyRaw(Signature verifier, byte[] raw) throws Exception {
        byte[] r = integer(raw, 0).toByteArray(), s = integer(raw, 32).toByteArray();
        byte[] signature = new byte[r.length + s.length + 6];
        signature[0] = 0x30;
        signature[1] = (byte)(signature.length - 2);
        signature[2] = signature[4 + r.length] = 2;
        signature[3] = (byte)r.length;
        signature[5 + r.length] = (byte)s.length;
        System.arraycopy(r, 0, signature, 4, r.length);
        System.arraycopy(s, 0, signature, 6 + r.length, s.length);
        return verifier.verify(signature);
    }

    private static BigInteger integer(byte[] bytes, int offset) {
        return new BigInteger(1, Arrays.copyOfRange(bytes, offset, offset + 32));
    }
    private static void fixed(byte[] input, byte[] output, int offset) {
        int length = Math.min(32, input.length);
        System.arraycopy(input, input.length - length, output, offset + 32 - length, length);
    }
    static String hex(byte[] bytes) {
        StringBuilder value = new StringBuilder(bytes.length * 2);
        for (byte item : bytes) value.append(Character.forDigit((item & 0xff) >> 4, 16))
            .append(Character.forDigit(item & 15, 16));
        return value.toString();
    }
}
