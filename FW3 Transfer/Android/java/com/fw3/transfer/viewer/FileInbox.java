package com.fw3.transfer.viewer;

import android.os.SystemClock;
import java.io.IOException;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.net.SocketTimeoutException;
import java.net.StandardSocketOptions;
import java.nio.file.DirectoryIteratorException;
import java.nio.channels.SelectionKey;
import java.nio.channels.Selector;
import java.nio.channels.ServerSocketChannel;
import java.security.KeyStore;
import java.util.ArrayDeque;
import java.util.LinkedHashMap;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.TimeUnit;

final class FileInbox implements AutoCloseable {
    private static final int MAX_COMMITTED_BATCHES = 64;
    private static final long COMMITTED_BATCH_MS = 30 * 60 * 1000;
    private final DeviceService service;
    private final KeyStore.PrivateKeyEntry identity;
    private final ArrayDeque<Waiting> waiting = new ArrayDeque<>();
    private final LinkedHashMap<BatchKey, SavedItem> commits = new LinkedHashMap<>();
    private volatile ServerSocketChannel listener;
    private long nextStagingCleanup;
    private volatile Selector lanEvents;
    private FileTransfer active;
    private volatile RelayReception relay;
    private volatile boolean closed;

    private record Waiting(Socket socket, long accepted) {}
    private record BatchKey(String peer, String token) {}
    private record SavedItem(long index, boolean folder, long expires) {}

    FileInbox(DeviceService service, KeyStore.PrivateKeyEntry identity) {
        this.service = service;
        this.identity = identity;
    }

    synchronized FileTransfer activeTransfer() { return active; }

    void pruneStaging() {
        long now = SystemClock.elapsedRealtime();
        if (now < nextStagingCleanup) return;
        nextStagingCleanup = now + TimeUnit.DAYS.toMillis(1);
        try { ReceiveStaging.prune(service.getCacheDir().toPath(), System.currentTimeMillis()); }
        catch (IOException | DirectoryIteratorException problem) {
            android.util.Log.w("FW3File", "Could not clean expired partial downloads", problem);
        }
    }
    synchronized boolean previouslySaved(String peer, byte[] token, long index, boolean folder) {
        var key = new BatchKey(peer, Transport.hex(token));
        var item = commits.get(key);
        if (item == null) return false;
        if (item.expires() <= SystemClock.elapsedRealtime()) {
            commits.remove(key);
            return false;
        }
        return item.index() == index && item.folder() == folder;
    }

    synchronized void rememberSaved(String peer, byte[] token, long index, boolean folder) {
        if (closed) return;
        var key = new BatchKey(peer, Transport.hex(token));
        commits.remove(key);
        commits.put(key, new SavedItem(index, folder, SystemClock.elapsedRealtime() + COMMITTED_BATCH_MS));
        if (commits.size() > MAX_COMMITTED_BATCHES) {
            var oldest = commits.keySet().iterator();
            oldest.next();
            oldest.remove();
        }
    }

    void start() { new Thread(this::listen, "FW3 file inbox").start(); }

    private void listen() {
        try (var server = ServerSocketChannel.open(); var events = Selector.open()) {
            synchronized (this) {
                if (closed) return;
                server.setOption(StandardSocketOptions.SO_REUSEADDR, true);
                server.bind(new InetSocketAddress(PeerDirectory.PORT), 8);
                server.configureBlocking(false);
                server.register(events, SelectionKey.OP_ACCEPT);
                listener = server;
                lanEvents = events;
            }
            while (!closed) {
                try (Socket socket = nextRequest(server, events)) {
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
                    catch (RuntimeException failure) {
                        if (!closed) service.report("파일 수신 중 오류가 발생했습니다.");
                    }
                    finally { synchronized (this) { active = null; } }
                }
            }
        } catch (IOException failure) {
            if (!closed) service.report("파일 수신을 시작할 수 없습니다.");
        } finally {
            lanEvents = null;
            listener = null;
            closeWaiting();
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

    private Socket nextRequest(ServerSocketChannel server, Selector events) throws IOException {
        synchronized (this) {
            while (!waiting.isEmpty()) {
                Waiting pending = waiting.removeFirst();
                if (SystemClock.elapsedRealtime() - pending.accepted() < 4_000) return pending.socket();
                closeSocket(pending.socket());
            }
        }
        return acceptSocket(server, events, null, 0);
    }

    private Socket acceptSocket(ServerSocketChannel server, Selector events, FileTransfer job, long deadline) throws IOException {
        while (!closed && (job == null || !job.isCancelled())) {
            long remaining = deadline - SystemClock.elapsedRealtime();
            if (deadline != 0 && remaining <= 0) throw new SocketTimeoutException("파일 수신 연결을 기다리는 시간이 초과되었습니다.");
            var socket = server.accept();
            if (socket != null) return socket.socket();
            if (deadline == 0) events.select();
            else events.select(remaining);
            events.selectedKeys().clear();
        }
        throw new IOException("파일을 받을 연결이 종료되었습니다.");
    }

    Socket acceptTransferSocket(InetAddress expected, FileTransfer job) throws IOException {
        var server = listener;
        var events = lanEvents;
        if (server == null || events == null) throw new IOException("파일 수신이 종료되었습니다.");
        long deadline = SystemClock.elapsedRealtime() + 7_000;
        while (!closed && !job.isCancelled()) {
            Socket next = acceptSocket(server, events, job, deadline);
            synchronized (this) {
                InetAddress address = next.getInetAddress();
                if (!closed && !job.isCancelled() && address.equals(expected)) return next;
                if (!closed && local(address) && waiting.size() < 4) {
                    waiting.addLast(new Waiting(next, SystemClock.elapsedRealtime()));
                    continue;
                }
            }
            closeSocket(next);
        }
        throw new IOException("파일을 받을 연결이 종료되었습니다.");
    }

    boolean approve(Transport transport, String key, String filename, long size, int count,
                    CompletableFuture<Boolean> decision) throws Exception {
        return !closed && service.approve(transport, key, filename, size, count, decision);
    }

    void wakeLan() {
        var events = lanEvents;
        if (events != null) events.wakeup();
    }

    private static boolean local(InetAddress address) {
        return address instanceof Inet4Address && (address.isSiteLocalAddress() || address.isLinkLocalAddress());
    }

    private static void closeSocket(Socket socket) {
        try { socket.close(); } catch (IOException ignored) {}
    }

    private synchronized void closeWaiting() {
        for (Waiting pending : waiting) closeSocket(pending.socket());
        waiting.clear();
    }

    @Override public synchronized void close() {
        if (closed) return;
        closed = true;
        commits.clear();
        var server = listener;
        closeWaiting();
        if (server != null) try { server.close(); }
        catch (IOException ignored) {}
        wakeLan();
        stopRelay(true);
        if (active != null) active.cancel();
    }
}
