package com.fw3.transfer.viewer;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.net.InetSocketAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.security.KeyStore;
import java.util.HashSet;
import java.util.Set;
import java.util.stream.Collectors;
import javax.net.ssl.SSLSocket;

final class RelayEnrollment implements AutoCloseable {
    private static final int PORT = 47642;
    private final DeviceService service;
    private final KeyStore.PrivateKeyEntry identity;
    private final PeerDirectory peers;
    private final String own;
    private final Set<String> attempted = new HashSet<>();
    private volatile ServerSocket listener;
    private volatile Transport incoming, outgoing;
    private volatile boolean closed;

    record Offer(String peer, String name, String host, int port, boolean hosted, boolean android) {}

    RelayEnrollment(DeviceService service, KeyStore.PrivateKeyEntry identity, PeerDirectory peers, String own) {
        this.service = service;
        this.identity = identity;
        this.peers = peers;
        this.own = own;
    }

    void start() { new Thread(this::listen, "FW3 external registration").start(); }

    private void listen() {
        try (var server = new ServerSocket()) {
            listener = server;
            if (closed) return;
            server.bind(new InetSocketAddress(PORT), 4);
            while (!closed) {
                Socket socket = server.accept();
                try { receive(socket); }
                catch (Exception ignored) { /* A stranger or cancelled invitation is isolated to its socket. */ }
            }
        } catch (IOException failure) {
            if (!closed) android.util.Log.w("FW3Enrollment", "Cannot receive LAN invitations", failure);
        } finally { listener = null; }
    }

    private void receive(Socket socket) throws Exception {
        var transport = new Transport(identity);
        incoming = transport;
        try {
            transport.replaceSocket(socket);
            if (closed || !peers.belongsToLan(socket.getInetAddress())) return;
            var tls = (SSLSocket) RemoteHost.tls(Transport.hostTlsIdentity()).getSocketFactory()
                .createSocket(socket, socket.getInetAddress().getHostAddress(), socket.getPort(), true);
            transport.acceptHostSocket(tls, socket);
            byte[] client = read(transport, 72), clientNonce = read(transport, 16);
            byte[] server = transport.publicKey(), serverNonce = Transport.nonce();
            var auth = new Proof(client, server, clientNonce, serverNonce, transport.binding());
            write(transport, server);
            write(transport, serverNonce);
            signAndSend(transport, auth, "FW3 server", new byte[0]);
            byte[] payload = read(transport, length(transport, 512));
            if (!Transport.verify(client, auth.transcript("FW3 request", payload), read(transport, 64)))
                return;
            var peer = Transport.hex(Transport.hash(client));
            if (peer.equals(own)) return;
            var fields = StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(payload)).toString().split("\n", -1);
            if (fields.length != 4 || !Set.of("H","P","A").contains(fields[0]) ||
                !fields[2].matches("[0-9]{1,5}") ||
                fields[3].length() > 47 || fields[3].codePoints().allMatch(Character::isWhitespace) ||
                fields[3].codePoints().anyMatch(Character::isISOControl))
                return;
            int port = Integer.parseInt(fields[2]);
            if (!RelayWebSocket.validEndpoint(fields[1], port)) return;
            var offer = new Offer(peer, fields[3], fields[1], port, fields[0].equals("H"), fields[0].equals("A"));
            boolean approved = service.approveRelayEnrollment(offer);
            respond(transport, auth, approved ? 'Y' : 'N');
            if (!approved) return;
            int keyLength = length(transport, 64);
            if (keyLength != (offer.hosted() ? 64 : 0)) return;
            byte[] secret = read(transport, keyLength);
            try {
                respond(transport, auth, service.applyRelayEnrollment(offer, secret) ? 'D' : 'N');
            } finally { java.util.Arrays.fill(secret, (byte)0); }
        } finally {
            transport.closeFileSocket();
            incoming = null;
        }
    }

    synchronized void discover() {
        if (closed || outgoing != null) return;
        var route = service.relayRoute();
        if (route == null) return;
        var nearby = peers.devices().stream().filter(PeerDirectory.Device::online).collect(Collectors.toList());
        attempted.retainAll(nearby.stream().map(PeerDirectory.Device::key).collect(Collectors.toSet()));
        var peer = nearby.stream().filter(p -> own.compareTo(p.key()) < 0 &&
            !attempted.contains(p.key()) && !peers.relayPeer(p.key())).findFirst().orElse(null);
        if (peer == null) return;
        attempted.add(peer.key());
        var transport = new Transport(identity);
        outgoing = transport;
        new Thread(() -> {
            try {
                if (!closed && invite(transport, peer, route))
                    peers.rememberRelay(peer.key(), peer.name(), peer.android());
            } catch (Exception ignored) { }
            finally {
                transport.closeFileSocket();
                synchronized (this) { outgoing = null; }
                discover();
            }
        }, "FW3 external registration request").start();
    }

    private boolean invite(Transport transport, PeerDirectory.Device peer, RelayRoute route) throws Exception {
        transport.openEnrollment(Transport.lanAddress(peer.address()), PORT);
        byte[] client = transport.publicKey(), clientNonce = Transport.nonce();
        write(transport, client);
        write(transport, clientNonce);
        byte[] server = read(transport, 72), serverNonce = read(transport, 16);
        var auth = new Proof(client, server, clientNonce, serverNonce, transport.binding());
        if (!peer.key().equals(Transport.hex(Transport.hash(server))) ||
            !Transport.verify(server, auth.transcript("FW3 server", new byte[0]), read(transport, 64))) return false;
        byte[] payload = ("A\n" + route.host() + "\n" + route.port() + "\n" + DeviceService.deviceName(service))
            .getBytes(StandardCharsets.UTF_8);
        write(transport, ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN).putLong(payload.length).array());
        write(transport, payload);
        signAndSend(transport, auth, "FW3 request", payload);
        transport.fileTimeout(80_000);
        if (decision(transport, auth) != 'Y') return false;
        write(transport, new byte[8]); // Both devices already have their own keys.
        transport.fileTimeout(10_000);
        return decision(transport, auth) == 'D';
    }

    @Override public void close() {
        closed = true;
        var socket = listener;
        if (socket != null) try { socket.close(); } catch (IOException ignored) {}
        var input = incoming;
        if (input != null) input.close();
        var output = outgoing;
        if (output != null) output.close();
    }

    private record Proof(byte[] client, byte[] server, byte[] clientNonce, byte[] serverNonce, byte[] tlsBinding) {
        byte[] transcript(String role, byte[] payload) {
            var bytes = new ByteArrayOutputStream();
            for (byte[] field : new byte[][]{role.getBytes(StandardCharsets.US_ASCII), client, server,
                    clientNonce, serverNonce, payload, tlsBinding}) bytes.write(field, 0, field.length);
            return bytes.toByteArray();
        }
    }

    private static byte[] read(Transport transport, int size) throws Exception {
        byte[] data = new byte[size];
        for (int offset = 0; offset < size;) {
            int count = transport.read(data, offset, size - offset);
            if (count <= 0) throw new IOException("Incomplete registration message");
            offset += count;
        }
        return data;
    }

    private static int length(Transport transport, int limit) throws Exception {
        long size = ByteBuffer.wrap(read(transport, 8)).order(ByteOrder.LITTLE_ENDIAN).getLong();
        if (size < 0 || size > limit) throw new IOException("Invalid registration message length");
        return (int)size;
    }

    private static void write(Transport transport, byte[] data) throws Exception { transport.write(data, data.length); }

    private static void signAndSend(Transport transport, Proof auth, String role, byte[] payload) throws Exception {
        write(transport, transport.sign(auth.transcript(role, payload)));
    }

    private static void respond(Transport transport, Proof auth, char result) throws Exception {
        byte[] code = {(byte)result};
        write(transport, code);
        signAndSend(transport, auth, "FW3 response", code);
    }

    private static char decision(Transport transport, Proof auth) throws Exception {
        byte[] code = read(transport, 1);
        if (!Transport.verify(auth.server(), auth.transcript("FW3 response", code), read(transport, 64)))
            throw new IOException("Invalid registration response");
        return (char)code[0];
    }
}
