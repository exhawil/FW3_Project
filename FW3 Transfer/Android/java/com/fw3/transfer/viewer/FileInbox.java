package com.fw3.transfer.viewer;

import android.os.SystemClock;
import java.io.IOException;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.security.KeyStore;
import java.util.ArrayDeque;

final class FileInbox implements AutoCloseable {
    private final DeviceService service;
    private final KeyStore.PrivateKeyEntry identity;
    private final ArrayDeque<Waiting> waiting = new ArrayDeque<>();
    private volatile ServerSocket listener;
    private FileTransfer active;
    private volatile boolean closed;

    private record Waiting(Socket socket, long accepted) {}

    FileInbox(DeviceService service, KeyStore.PrivateKeyEntry identity) {
        this.service = service;
        this.identity = identity;
    }

    void start() { new Thread(this::listen, "FW3 file inbox").start(); }

    private void listen() {
        try (var server = new ServerSocket()) {
            listener = server;
            if (closed) return;
            server.setReuseAddress(true);
            server.bind(new InetSocketAddress(PeerDirectory.PORT), 8);
            while (!closed) {
                try (Socket socket = nextRequest(server)) {
                    InetAddress address = socket.getInetAddress();
                    if (!local(address)) continue;
                    var job = new FileTransfer(service, identity, address, "", service::report, service::report);
                    synchronized (this) {
                        if (closed) break;
                        active = job;
                    }
                    try { job.receive(this, socket); }
                    finally { synchronized (this) { active = null; } }
                }
            }
        } catch (IOException failure) {
            if (!closed) service.report("파일 수신을 시작할 수 없습니다.");
        } finally {
            listener = null;
            for (Waiting pending : waiting) closeSocket(pending.socket());
            waiting.clear();
        }
    }

    private Socket nextRequest(ServerSocket server) throws IOException {
        while (!waiting.isEmpty()) {
            Waiting pending = waiting.removeFirst();
            if (SystemClock.elapsedRealtime() - pending.accepted() < 4_000) return pending.socket();
            closeSocket(pending.socket());
        }
        server.setSoTimeout(0);
        return server.accept();
    }

    Socket acceptTransferSocket(InetAddress expected) throws IOException {
        ServerSocket server = listener;
        if (server == null) throw new IOException("파일 수신이 종료되었습니다.");
        long end = SystemClock.elapsedRealtime() + 7_000;
        while (!closed) {
            long remaining = end - SystemClock.elapsedRealtime();
            if (remaining <= 0) break;
            server.setSoTimeout((int) remaining);
            Socket next = server.accept();
            InetAddress address = next.getInetAddress();
            if (address.equals(expected)) return next;
            if (local(address) && waiting.size() < 4) waiting.addLast(new Waiting(next, SystemClock.elapsedRealtime()));
            else closeSocket(next);
        }
        throw new IOException("파일을 받을 연결이 종료되었습니다.");
    }

    boolean approve(String key, String filename, long size, int count) throws Exception {
        return !closed && service.approve(key, filename, size, count);
    }

    private static boolean local(InetAddress address) {
        return address instanceof Inet4Address && (address.isSiteLocalAddress() || address.isLinkLocalAddress());
    }

    private static void closeSocket(Socket socket) {
        try { socket.close(); } catch (IOException ignored) {}
    }

    @Override public synchronized void close() {
        closed = true;
        if (active != null) active.cancel();
        ServerSocket server = listener;
        try { if (server != null) server.close(); } catch (IOException ignored) {}
    }
}
