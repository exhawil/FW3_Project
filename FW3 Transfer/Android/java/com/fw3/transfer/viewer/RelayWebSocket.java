package com.fw3.transfer.viewer;

import java.io.BufferedInputStream;
import java.io.ByteArrayOutputStream;
import java.io.DataInputStream;
import java.io.EOFException;
import java.io.IOException;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.security.SecureRandom;
import java.util.Base64;
import javax.net.ssl.SSLParameters;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.SSLSocketFactory;

final class RelayWebSocket {
    static final String PREFIX = "wss://";
    private static final int FRAME_LIMIT = 1024 * 1024, BUFFER_SIZE = 32 * 1024;
    private static final SecureRandom RANDOM = new SecureRandom();

    static boolean validEndpoint(String host, int port) {
        if (host == null || host.isEmpty() || port < 1 || port > 65535) return false;
        if (!host.startsWith(PREFIX)) return host.matches("[a-zA-Z0-9.:-]{1,253}");
        return port == 443 && host.length() <= 259 && host.substring(PREFIX.length()).matches(
            "([a-zA-Z0-9](?:[a-zA-Z0-9-]{0,61}[a-zA-Z0-9])?\\.)+[a-zA-Z0-9](?:[a-zA-Z0-9-]{0,61}[a-zA-Z0-9])?");
    }

    static Socket connect(String host, Socket edge, int timeout, RelayRoute.SocketOwner owner) throws IOException {
        Socket local = null, bridge = null;
        SSLSocket tls = null;
        boolean connected = false;
        try {
            tls = (SSLSocket)((SSLSocketFactory)SSLSocketFactory.getDefault()).createSocket(edge, host, 443, true);
            SSLParameters parameters = tls.getSSLParameters();
            parameters.setEndpointIdentificationAlgorithm("HTTPS");
            tls.setSSLParameters(parameters);
            tls.startHandshake();
            var input = new DataInputStream(new BufferedInputStream(tls.getInputStream(), BUFFER_SIZE));
            var output = tls.getOutputStream();
            upgrade(host, input, output);
            try (var listener = new ServerSocket(0, 1, InetAddress.getByName("127.0.0.1"))) {
                local = new RelaySocket(edge);
                local.connect(listener.getLocalSocketAddress(), timeout);
                bridge = listener.accept();
            }
            if (local.getLocalPort() != bridge.getPort()) throw new IOException("Unrelated loopback connection");
            local.setTcpNoDelay(true);
            local.setSoTimeout(timeout);
            bridge.setTcpNoDelay(true);
            // A live relay can remain silent while it waits for an offer or a presence change.
            tls.setSoTimeout(0);
            var channel = new RelayWebSocket(edge, tls, bridge, input, output);
            owner.attach(local);
            new Thread(channel::receive, "FW3 relay websocket read").start();
            new Thread(channel::transmit, "FW3 relay websocket write").start();
            connected = true;
            return local;
        } finally {
            if (!connected) {
                close(local);
                close(bridge);
                close(edge);
                close(tls);
            }
        }
    }

    private static final class RelaySocket extends Socket {
        private final Socket edge;

        RelaySocket(Socket edge) { this.edge = edge; }

        @Override public void close() throws IOException {
            try { super.close(); }
            finally { edge.close(); }
        }
    }

    private final Socket edge, tls, bridge;
    private final DataInputStream input;
    private final OutputStream output;
    private final byte[] outboundFrame = new byte[BUFFER_SIZE + 8];

    private RelayWebSocket(Socket edge, Socket tls, Socket bridge, DataInputStream input, OutputStream output) {
        this.edge = edge;
        this.tls = tls;
        this.bridge = bridge;
        this.input = input;
        this.output = output;
    }

    private static void upgrade(String host, DataInputStream input, OutputStream output) throws IOException {
        var nonce = new byte[16];
        RANDOM.nextBytes(nonce);
        var key = Base64.getEncoder().encodeToString(nonce);
        String request = "GET /fw3-relay HTTP/1.1\r\nHost: " + host + "\r\nUpgrade: websocket\r\n" +
            "Connection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: " + key + "\r\n\r\n";
        output.write(request.getBytes(StandardCharsets.US_ASCII));
        var header = new ByteArrayOutputStream();
        int last = 0;
        for (;;) {
            if (header.size() == 8192) throw new IOException("Cloudflare WebSocket response is too large");
            int value = input.readUnsignedByte();
            header.write(value);
            last = (last << 8) | value;
            if (last == 0x0d0a0d0a) break;
        }
        String[] lines = header.toString(StandardCharsets.US_ASCII.name()).split("\r\n");
        if (!lines[0].matches("HTTP/1\\.1 101(?: .*)?")) throw new IOException("Cloudflare tunnel: " + lines[0]);
        String expected;
        try {
            expected = Base64.getEncoder().encodeToString(MessageDigest.getInstance("SHA-1").digest(
                (key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").getBytes(StandardCharsets.US_ASCII)));
        } catch (NoSuchAlgorithmException impossible) { throw new IOException(impossible); }
        for (String line : lines) {
            int colon = line.indexOf(':');
            if (colon > 0 && line.substring(0, colon).equalsIgnoreCase("Sec-WebSocket-Accept") &&
                line.substring(colon + 1).trim().equals(expected)) return;
        }
        throw new IOException("Cloudflare WebSocket handshake could not be verified");
    }

    private void receive() {
        try {
            var destination = bridge.getOutputStream();
            var bytes = new byte[BUFFER_SIZE];
            boolean fragmented = false;
            for (;;) {
                int flags = input.readUnsignedByte(), length = input.readUnsignedByte(), op = flags & 15;
                boolean control = op >= 8;
                if ((length & 128) != 0 || (flags & 0x70) != 0 ||
                    (control && ((flags & 128) == 0 || length > 125)) ||
                    (op != 0 && op != 2 && op != 8 && op != 9 && op != 10) ||
                    (!control && ((op == 0) != fragmented))) throw new IOException("Invalid WebSocket frame");
                long size = length == 126 ? input.readUnsignedShort() : length == 127 ? input.readLong() : length;
                if (size < 0 || size > FRAME_LIMIT) throw new IOException("WebSocket frame is too large");
                if (op == 8) return;
                if (!control) fragmented = (flags & 128) == 0;
                if (control) {
                    input.readFully(bytes, 0, (int)size);
                    if (op == 9) frame(10, bytes, (int)size);
                    continue;
                }
                while (size > 0) {
                    int count = (int)Math.min(size, bytes.length);
                    input.readFully(bytes, 0, count);
                    destination.write(bytes, 0, count);
                    size -= count;
                }
            }
        } catch (EOFException ignored) {
        } catch (IOException ignored) {
            // Closing the loopback stream propagates read failures to the relay operation.
        } finally {
            close(bridge);
            close(edge);
            close(tls);
        }
    }

    private void transmit() {
        try {
            var source = bridge.getInputStream();
            var bytes = new byte[BUFFER_SIZE];
            for (int count; (count = source.read(bytes)) >= 0;) frame(2, bytes, count);
            frame(8, bytes, 0);
        } catch (IOException ignored) {
        } finally {
            close(bridge);
            close(edge);
            close(tls);
        }
    }

    private synchronized void frame(int op, byte[] bytes, int size) throws IOException {
        outboundFrame[0] = (byte)(128 | op);
        int index = 2;
        if (size < 126) outboundFrame[1] = (byte)(128 | size);
        else {
            outboundFrame[1] = (byte)(128 | 126);
            outboundFrame[index++] = (byte)(size >> 8);
            outboundFrame[index++] = (byte)size;
        }
        int mask = RANDOM.nextInt();
        for (int i = 0; i < 4; ++i) outboundFrame[index++] = (byte)(mask >> (8 * i));
        for (int i = 0; i < size; ++i) outboundFrame[index + i] = (byte)(bytes[i] ^ outboundFrame[index - 4 + i % 4]);
        output.write(outboundFrame, 0, index + size);
    }

    private static void close(Socket socket) {
        if (socket != null) try { socket.close(); } catch (IOException ignored) {}
    }
}
