package com.fw3.transfer.viewer;

import java.io.IOException;
import java.net.BindException;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.StandardSocketOptions;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.channels.DatagramChannel;
import java.nio.channels.SelectionKey;
import java.nio.channels.Selector;
import java.security.GeneralSecurityException;
import java.util.Arrays;
import javax.crypto.AEADBadTagException;
import javax.crypto.Cipher;
import javax.crypto.spec.GCMParameterSpec;
import javax.crypto.spec.SecretKeySpec;

final class VideoDatagrams implements AutoCloseable {
    private static final int HEADER = 16, TAG = 16, FRAGMENT = 1152, GROUP = 8, PACKET = HEADER + FRAGMENT + TAG;
    private static final int DATA = 0, PARITY = 1, OPEN = 2, OPENED = 3, RECOVER = 4, REPAIR = 5, CHECKPOINT = 6;
    private static final int WHOLE_FRAME_REPLAY = 0xffff, MAX_WHOLE_FRAME_REPLAY = 128 * 1024;
    private static final long FIRST_IDLE_CHECKPOINT = 50_000_000L, SECOND_IDLE_CHECKPOINT = 120_000_000L;
    private static final long DEADLINE = 25_000_000L;
    private static final byte[] EMPTY = new byte[0];
    private static final byte[] PATH_PROBE = new byte[FRAGMENT];
    private final DatagramChannel socket;
    private final Selector ready;
    private final SecretKeySpec key;
    private final Cipher protect, unprotect;
    private final ByteBuffer sent = ByteBuffer.allocate(PACKET).order(ByteOrder.LITTLE_ENDIAN);
    private final ByteBuffer received = ByteBuffer.allocate(sent.capacity() + 1).order(ByteOrder.LITTLE_ENDIAN);
    private final ByteBuffer feedback = ByteBuffer.allocate(HEADER + FRAGMENT).order(ByteOrder.LITTLE_ENDIAN);
    private final byte[] parity = new byte[FRAGMENT], outgoingNonce = new byte[12], incomingNonce = new byte[12];
    private final PacketCache[] cache = {new PacketCache(), new PacketCache()};
    private final PacketCache keyCache = new PacketCache();
    private final ByteBuffer checkpoint = ByteBuffer.allocate(HEADER + TAG).order(ByteOrder.LITTLE_ENDIAN);
    private long checkpointFrame;
    private long frameSentAt;
    private int idleCheckpoints;
    private long frame, recovery, protectUntil;
    private boolean localLoss;

    private enum Replay { IGNORED, SENT, REFRESH }

    private static final class PacketCache {
        ByteBuffer bytes = ByteBuffer.allocate(0);
        boolean[] repaired = new boolean[0];
        long frame, started;
        int size, sent;
        boolean replayed;

        void begin(long id, int length, int fragments) {
            if (bytes.capacity() < fragments * PACKET)
                bytes = ByteBuffer.allocate(fragments * PACKET).order(ByteOrder.LITTLE_ENDIAN);
            if (repaired.length < fragments) repaired = new boolean[fragments];
            else Arrays.fill(repaired, 0, fragments, false);
            frame = id;
            size = length;
            sent = 0;
            replayed = false;
            started = System.nanoTime();
        }

        boolean current() {
            return age() < window();
        }

        long age() {
            return System.nanoTime() - started;
        }

        long window() {
            return DEADLINE + Math.min(150_000L, (size * 2L + 24) / 25) * 1000L;
        }

        boolean retransmit(DatagramChannel socket, long id, int index) throws IOException {
            if (id != frame || index >= sent || repaired[index] || age() >= window() + 75_000_000L) return false;
            repaired[index] = true;
            return send(socket, index);
        }

        Replay replayFrame(DatagramChannel socket, long id) throws IOException {
            if (id != frame || replayed || age() >= 400_000_000L ||
                    sent != (size + FRAGMENT - 1) / FRAGMENT) return Replay.IGNORED;
            replayed = true;
            if (size > MAX_WHOLE_FRAME_REPLAY) return Replay.REFRESH;
            for (int i = 0; i < sent; ++i) if (!send(socket, i)) return Replay.REFRESH;
            return Replay.SENT;
        }

        private boolean send(DatagramChannel socket, int index) throws IOException {
            final int offset = index * PACKET;
            final int count = HEADER + Math.min(FRAGMENT, size - index * FRAGMENT) + TAG;
            bytes.clear().position(offset).limit(offset + count);
            return socket.write(bytes) == count;
        }
    }

    VideoDatagrams(InetAddress address, int port, byte[] secret) throws IOException, GeneralSecurityException {
        key = new SecretKeySpec(secret, "AES");
        protect = Cipher.getInstance("AES/GCM/NoPadding");
        unprotect = Cipher.getInstance("AES/GCM/NoPadding");
        socket = DatagramChannel.open();
        Selector open = null;
        try {
            socket.setOption(StandardSocketOptions.SO_RCVBUF, 1024 * 1024);
            if (port != 0) socket.setOption(StandardSocketOptions.SO_SNDBUF, 1024 * 1024);
            socket.configureBlocking(false);
            try {
                socket.bind(new InetSocketAddress(address, port));
            } catch (BindException busy) {
                if (port == 0) throw busy;
                socket.bind(new InetSocketAddress(address, 0));
            }
            open = Selector.open();
            socket.register(open, SelectionKey.OP_READ);
        } catch (IOException | RuntimeException failure) {
            if (open != null) open.close();
            socket.close();
            throw failure;
        }
        ready = open;
    }

    int port() throws IOException { return ((InetSocketAddress) socket.getLocalAddress()).getPort(); }

    private boolean probe(int kind) throws IOException, GeneralSecurityException {
        seal(sent, 0, 1, 0, 0, kind, 0, PATH_PROBE, 0, PATH_PROBE.length);
        final int size = sent.remaining();
        final boolean first = socket.write(sent) == size;
        sent.rewind();
        return socket.write(sent) == size || first;
    }

    boolean announce(InetAddress host, int port) throws IOException, GeneralSecurityException {
        socket.connect(new InetSocketAddress(host, port));
        return probe(OPEN);
    }

    boolean accept() throws IOException, GeneralSecurityException {
        final long end = System.nanoTime() + 350_000_000L;
        for (;;) {
            long ms = (end - System.nanoTime()) / 1_000_000L;
            if (ms <= 0 || ready.select(ms) == 0) return false;
            ready.selectedKeys().clear();
            received.clear();
            final var source = socket.receive(received);
            if (source == null || decode(feedback, 0) != HEADER + FRAGMENT || feedback.get(14) != OPEN ||
                feedback.getLong(0) != 1) continue;
            socket.connect(source);
            return probe(OPENED);
        }
    }

    boolean confirm() throws IOException, GeneralSecurityException {
        final long end = System.nanoTime() + 350_000_000L;
        for (;;) {
            long ms = (end - System.nanoTime()) / 1_000_000L;
            if (ms <= 0) return false;
            if (read(feedback, (int) ms) == HEADER + FRAGMENT &&
                    feedback.get(14) == OPENED && feedback.getLong(0) == 1) return true;
        }
    }

    boolean sendFrame(byte[] bytes, int start, int size, boolean keyFrame)
            throws IOException, GeneralSecurityException {
        final long id = ++frame;
        // Arm only after the last packet has been submitted.
        idleCheckpoints = 2;
        final int fragments = (size + FRAGMENT - 1) / FRAGMENT;
        final boolean recover = keyFrame || System.nanoTime() < protectUntil;
        final int flags = keyFrame ? 1 : 0;
        final var retained = keyFrame ? keyCache : cache[(int) (id & 1)];
        retained.begin(id, size, fragments);
        for (int first = 0; first < fragments; first += GROUP) {
            if (!retained.current()) {
                localLoss = true;
                return false;
            }
            if (recover) Arrays.fill(parity, (byte) 0);
            for (int i = first; i < Math.min(first + GROUP, fragments); ++i) {
                int count = Math.min(FRAGMENT, size - i * FRAGMENT);
                int offset = start + i * FRAGMENT;
                if (recover) for (int j = 0; j < count; ++j) parity[j] ^= bytes[offset + j];
                if (!emit(retained.bytes, i * PACKET, id, size, i, DATA, flags, bytes, offset, count)) {
                    localLoss = true;
                    return false;
                }
                retained.sent = i + 1;
            }
            if (recover && !emit(id, size, first / GROUP, PARITY, flags, parity, 0, parity.length)) {
                localLoss = true;
                return false;
            }
        }
        frameSentAt = System.nanoTime();
        idleCheckpoints = 0;
        return true;
    }

    boolean needsKeyFrame() throws IOException, GeneralSecurityException {
        final long idle = System.nanoTime() - frameSentAt;
        if (frame != 0 && (idleCheckpoints == 0 && idle >= FIRST_IDLE_CHECKPOINT ||
                idleCheckpoints == 1 && idle >= SECOND_IDLE_CHECKPOINT)) {
            checkpoint();
            idleCheckpoints = idle >= SECOND_IDLE_CHECKPOINT ? 2 : 1;
        }
        boolean requested = localLoss;
        localLoss = false;
        while (read(feedback, 0) > 0) {
            final long id = feedback.getLong(0);
            if (feedback.position() != HEADER || feedback.getInt(8) != 0 || feedback.get(15) != 0) continue;
            if (feedback.get(14) == REPAIR) {
                int index = Short.toUnsignedInt(feedback.getShort(12));
                var recent = cache[(int) (id & 1)];
                if (index == WHOLE_FRAME_REPLAY) {
                    if (id <= 0 || id > frame || frame - id > 1) continue;
                    var replay = recent.replayFrame(socket, id);
                    if (replay == Replay.IGNORED) replay = keyCache.replayFrame(socket, id);
                    if (replay != Replay.IGNORED) protectUntil = System.nanoTime() + 3_000_000_000L;
                    if (replay == Replay.REFRESH) requested = true;
                } else if (recent.retransmit(socket, id, index) || keyCache.retransmit(socket, id, index)) {
                    protectUntil = System.nanoTime() + 3_000_000_000L;
                }
            } else if (feedback.get(14) == RECOVER && id > recovery && feedback.getShort(12) == 0) {
                recovery = id;
                protectUntil = System.nanoTime() + 3_000_000_000L;
                requested = true;
            }
        }
        return requested;
    }

    void checkpoint() throws IOException, GeneralSecurityException {
        if (frame == 0) return;
        if (frame != checkpointFrame) {
            seal(checkpoint, 0, frame, 0, 0, CHECKPOINT, 0, EMPTY, 0, 0);
            checkpointFrame = frame;
        }
        socket.write(checkpoint.position(0));
    }

    void wakeEncoder() { ready.wakeup(); }

    void awaitEncoder(long maxMillis) throws IOException {
        if (maxMillis <= 0 || localLoss) return;
        if (frame != 0 && idleCheckpoints < 2) {
            long due = idleCheckpoints == 0 ? FIRST_IDLE_CHECKPOINT : SECOND_IDLE_CHECKPOINT;
            long remaining = due - (System.nanoTime() - frameSentAt);
            if (remaining <= 0) return;
            maxMillis = Math.min(maxMillis, (remaining + 999_999L) / 1_000_000L);
        }
        // select(0) waits indefinitely. wakeup() also covers a callback
        // arriving between the queue check and the select call.
        ready.select(maxMillis);
        ready.selectedKeys().clear();
    }

    void request(long sequence) throws IOException, GeneralSecurityException {
        emit(sequence, 0, 0, RECOVER, 0, EMPTY, 0, 0);
    }

    void repair(long sequence, int index) throws IOException, GeneralSecurityException {
        emit(sequence, 0, index, REPAIR, 0, EMPTY, 0, 0);
    }

    int read(ByteBuffer output, int timeout) throws IOException, GeneralSecurityException {
        // After the path handshake the socket is connected and nonblocking.
        // Drain queued packets directly; sleep only when there is nothing to read.
        received.clear();
        if (socket.read(received) > 0) return decode(output, 0);
        if (timeout == 0) return 0;
        final long deadline = timeout > 0 ? System.nanoTime() + timeout * 1_000_000L : 0;
        for (;;) {
            if (timeout < 0) ready.select();
            else {
                long remaining = deadline - System.nanoTime();
                if (remaining <= 0) return 0;
                ready.select((remaining + 999_999L) / 1_000_000L);
            }
            // A queued readiness notification can refer to a packet already read above.
            // Preserve the original timeout on a stale wakeup.
            ready.selectedKeys().clear();
            if (socket.read(received) > 0) return decode(output, 0);
        }
    }

    private boolean emit(long id, int size, int index, int kind, int flags, byte[] bytes, int offset, int length)
            throws IOException, GeneralSecurityException {
        return emit(sent, 0, id, size, index, kind, flags, bytes, offset, length);
    }

    private boolean emit(ByteBuffer output, int start, long id, int size, int index, int kind, int flags,
                         byte[] bytes, int offset, int length) throws IOException, GeneralSecurityException {
        seal(output, start, id, size, index, kind, flags, bytes, offset, length);
        final int count = output.remaining();
        return socket.write(output) == count;
    }

    private void seal(ByteBuffer output, int start, long id, int size, int index, int kind, int flags,
                      byte[] bytes, int offset, int length) throws GeneralSecurityException {
        output.clear().position(start);
        output.putLong(id).putInt(size).putShort((short) index).put((byte) kind).put((byte) flags);
        nonce(output.array(), start, outgoingNonce);
        protect.init(Cipher.ENCRYPT_MODE, key, new GCMParameterSpec(128, outgoingNonce));
        protect.updateAAD(output.array(), start, HEADER);
        protect.doFinal(bytes, offset, length, output.array(), start + HEADER);
        output.position(start).limit(start + HEADER + length + TAG);
    }

    // The direct buffer size sets the burst limit. A short packet always ends
    // a burst so native code needs only the total byte count to split it.
    int readBurst(ByteBuffer output, int timeout) throws IOException, GeneralSecurityException {
        final int stride = HEADER + FRAGMENT;
        int length = read(output, timeout);
        int used = length;
        while (length == stride && output.capacity() - used >= stride) {
            // Return a complete frame immediately even if its last fragment
            // fills the slot. Never hold it behind a later queued frame.
            if (received.get(14) != DATA ||
                (Short.toUnsignedInt(received.getShort(12)) + 1) * FRAGMENT >= received.getInt(8)) break;
            received.clear();
            if (socket.read(received) <= 0) break;
            length = decode(output, used);
            used += length;
        }
        return used;
    }

    private int decode(ByteBuffer output, int offset) throws GeneralSecurityException {
        final int length = received.position();
        if (length < HEADER + TAG || length > sent.capacity()) return 0;
        byte[] wire = received.array();
        nonce(wire, 0, incomingNonce);
        unprotect.init(Cipher.DECRYPT_MODE, key, new GCMParameterSpec(128, incomingNonce));
        unprotect.updateAAD(wire, 0, HEADER);
        received.limit(length).position(HEADER);
        output.clear().position(offset).put(wire, 0, HEADER);
        try {
            return HEADER + unprotect.doFinal(received, output);
        } catch (AEADBadTagException rejected) {
            return 0;
        }
    }

    private static void nonce(byte[] header, int start, byte[] destination) {
        System.arraycopy(header, start, destination, 0, 8);
        System.arraycopy(header, start + 12, destination, 8, 3);
    }

    @Override public void close() {
        ready.wakeup();
        try { socket.close(); } catch (IOException ignored) {}
        try { ready.close(); } catch (IOException ignored) {}
    }
}
