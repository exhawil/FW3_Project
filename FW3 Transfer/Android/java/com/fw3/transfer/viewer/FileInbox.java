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
    private volatile RelayReception relay;
    private volatile boolean closed;

    private record Waiting(Socket socket, long accepted) {}

    FileInbox(DeviceService service, KeyStore.PrivateKeyEntry identity) {
        this.service = service;
        this.identity = identity;
    }

    synchronized FileTransfer activeTransfer() { return active; }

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
                    job.observeTransfer(service::refreshTransferUi);
                    synchronized (this) {
                        if (closed) break;
                        if (active != null) continue;
                        active = job;
                    }
                    try { job.receive(this, socket, false); }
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

    synchronized void startRelay(RelayRoute route, String local) {
        if (closed) return;
        stopRelay(false);
        relay = new RelayReception(route, local);
        new Thread(relay::run, "FW3 relay file inbox").start();
    }

    synchronized void reconnectRelay() {
        var previous = relay;
        if (previous != null && previous.receiving == null) startRelay(previous.route, previous.local);
    }

    synchronized void stopRelay(boolean cancelActive) {
        var previous = relay;
        relay = null;
        if (previous != null) {
            if (previous.receiving != null) {
                if (cancelActive) previous.receiving.cancel();
            } else if (previous.pending != null) closeSocket(previous.pending);
        }
    }

    private final class RelayReception {
        private final RelayRoute route;
        private final String local;
        private Socket pending;
        private FileTransfer receiving;

        RelayReception(RelayRoute route, String local) {
            this.route = route;
            this.local = local;
        }

        void run() {
            while (relay == this && !closed) {
                try (var socket = route.connectLobby(5000, candidate -> {
                    synchronized (FileInbox.this) {
                        if (relay != this || closed) throw new IOException("파일 수신이 종료되었습니다.");
                        pending = candidate;
                    }
                })) {
                    RelayRoute.Match match = route.waitForFiles(socket, local, 50_000);
                    if (match == null) continue;
                    try (Socket paired = match.socket()) {
                        if (!service.relayContact(match.peer())) continue;
                        var job = new FileTransfer(service, identity, null, match.peer(), service::report, service::report, route);
                        job.observeTransfer(service::refreshTransferUi);
                        synchronized (FileInbox.this) {
                            if (relay != this || closed || active != null) continue;
                            pending = paired;
                            receiving = job;
                            active = job;
                        }
                        try { job.receive(FileInbox.this, paired, paired != socket); }
                        finally {
                            synchronized (FileInbox.this) {
                                receiving = null;
                                active = null;
                            }
                        }
                    }
                } catch (Exception problem) {
                    if (relay == this && !closed) SystemClock.sleep(1000);
                } finally {
                    synchronized (FileInbox.this) { pending = null; }
                }
            }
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
        stopRelay(true);
        if (active != null) active.cancel();
        ServerSocket server = listener;
        try { if (server != null) server.close(); } catch (IOException ignored) {}
    }
}
