package com.fw3.transfer.viewer;

import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Context;
import android.net.Uri;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.provider.MediaStore;
import android.provider.OpenableColumns;
import android.provider.DocumentsContract;

import java.io.EOFException;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.net.SocketException;
import java.net.SocketTimeoutException;
import java.net.UnknownHostException;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.security.KeyStore;
import java.security.MessageDigest;
import java.util.HashSet;
import java.util.Set;
import java.util.List;
import java.util.function.Consumer;
import javax.net.ssl.SSLException;
import javax.net.ssl.SSLHandshakeException;
import javax.net.ssl.SSLPeerUnverifiedException;

final class FileTransfer {
    private static final int PORT = 47639;
    private static final int[] RETRY_DELAYS_MS = {750, 1500, 3000, 6000, 8000, 10000};
    private static final int[] RECEIVE_RETRY_DELAYS_MS = {100, 250, 500, 1000, 2000, 3000};
    private final Context context;
    private final ContentResolver resolver;
    private final KeyStore.PrivateKeyEntry identity;
    private final InetAddress peer;
    private final String pin;
    private final RelayRoute fallback;
    private RelayRoute route;
    private boolean lanOpened;
    private final Consumer<String> status, completion;
    private final Set<Transport> connections = new HashSet<>();
    private FileInbox inbox;
    private Socket firstSocket;
    private boolean firstDirect;
    private volatile String connectionPath = "LAN";
    private volatile boolean cancelled;
    private boolean paused;
    private ControlLink control;
    private Runnable transferChanged = () -> {};
    record Progress(String file, String route, long done, long total, long currentRate, long averageRate,
                    long updatedAt) {}
    private volatile Progress progress;
    // Progress counters are written only by the payload worker.
    private String progressFile;
    private long progressTotal, progressDone, transmitted, startedAt, sampledAt, sampledBytes, publishedAt, currentRate;
    private int published;
    private boolean receiveApproved;
    private Uri download;
    private ParcelFileDescriptor target;
    private File staging;
    private String downloadName;
    private Uri folder;
    private FolderTransfer activeFolder;
    private boolean requestedFolderLocation;

    FileTransfer(Context context, KeyStore.PrivateKeyEntry identity, InetAddress peer,
                 String pin, Consumer<String> status, Consumer<String> completion) {
        this(context, identity, peer, pin, status, completion, null);
    }

    FileTransfer(Context context, KeyStore.PrivateKeyEntry identity, InetAddress peer,
                 String pin, Consumer<String> status, Consumer<String> completion, RelayRoute route) {
        this.route = peer == null ? route : null;
        this.fallback = peer == null ? null : route;
        this.context = context;
        resolver = context.getContentResolver();
        this.identity = identity;
        this.peer = peer;
        this.pin = pin;
        this.status = status;
        this.completion = completion;
    }

    private native String runTransfer(String expected, byte[] filename, int fd, long size);
    private native String runFolder(String expected, byte[] name, byte[] manifest, long size);

    byte[] senderName() { return DeviceService.deviceName(context).getBytes(StandardCharsets.UTF_8); }

    void start(List<Uri> sources) {
        new Thread(() -> {
            String result;
            try {
                result = "보낼 파일이 없습니다.";
                int completed = 0;
                for (Uri source : sources) {
                    String problem = send(source);
                    if (problem != null) {
                        result = completed == 0 ? problem : completed + "개 보냄 · " + problem;
                        break;
                    }
                    result = ++completed + "개 파일을 보냈습니다.";
                }
            } catch (Exception problem) {
                result = cancelled ? "파일 전송을 취소했습니다." : "파일 전송 · " + problem.getMessage();
            } finally {
                cancel();
                discardDownload();
            }
            completion.accept(result);
        }, "FW3 file transfer").start();
    }

    void startFolder(Uri source) {
        new Thread(() -> {
            String result;
            message("보낼 폴더를 읽고 있습니다…");
            try (var prepared = FolderTransfer.source(context, this, source)) {
                activeFolder = prepared;
                message("상대 기기의 폴더 수신 승인을 기다리는 중…");
                String failure = runFolder(pin, prepared.nameBytes(), prepared.manifest, prepared.size);
                result = failure == null ? "폴더를 보냈습니다." : failure;
            } catch (Exception problem) {
                result = "폴더 전송 · " + problem.getMessage();
            } finally {
                activeFolder = null;
                if (cancelled) result = "폴더 전송을 취소했습니다.";
                cancel();
            }
            completion.accept(result);
        }, "FW3 folder transfer").start();
    }

    boolean canReceiveFolder() {
        if (folder != null) return true;
        if (!requestedFolderLocation) message("폴더를 받으려면 설정에서 다운로드 위치를 선택하세요.");
        requestedFolderLocation = true;
        return false;
    }

    void prepareFolder(byte[] name, byte[] id, byte[] manifest, long size, String sender) throws Exception {
        if (activeFolder != null) activeFolder.close();
        activeFolder = FolderTransfer.destination(context, this, folder, name, id, manifest, size, sender);
    }

    int folderCount() { return activeFolder.fileCount(); }
    long folderSize(int index) { return activeFolder.fileSize(index); }
    int openFolderFile(int index) throws Exception { return activeFolder.openFile(index); }
    void closeFolderFile() throws Exception { activeFolder.closeFile(); }

    void publishFolder() throws Exception {
        activeFolder.publish(folder);
        activeFolder.close();
        activeFolder = null;
        published++;
    }

    void activeTransport(Transport transport) {
        connectionPath = transport.connectionPath();
        message(connectionPath + " · 전송 중");
    }

    void folderItem(String name) { progressFile = name.replace('\\', '/'); }

    void beginProgress(byte[] name, long size) {
        progressFile = new String(name, StandardCharsets.UTF_8);
        progressTotal = size;
        progressDone = transmitted = startedAt = sampledAt = sampledBytes = publishedAt = currentRate = 0;
        progress = new Progress(progressFile, connectionPath, 0, size, 0, 0, SystemClock.elapsedRealtime());
        transferChanged.run();
    }

    void updateProgress(long resumed, long newBytes) {
        long now = SystemClock.elapsedRealtime();
        if (startedAt == 0) startedAt = sampledAt = now;
        boolean firstResume = progressDone == 0 && resumed != 0;
        progressDone += resumed + newBytes;
        transmitted += newBytes;
        if (!firstResume && progressDone != progressTotal && now - publishedAt < 250) return;
        if (now - sampledAt >= 250 || progressDone == progressTotal) {
            currentRate = rate(transmitted - sampledBytes, now - sampledAt);
            sampledBytes = transmitted;
            sampledAt = now;
        }
        publishedAt = now;
        progress = new Progress(progressFile, connectionPath, progressDone, progressTotal,
            currentRate, rate(transmitted, now - startedAt), now);
        transferChanged.run();
    }

    private static long rate(long bytes, long elapsed) {
        return elapsed == 0 ? 0 : Math.round(bytes * 1000.0 / elapsed);
    }

    Progress progress() { return progress; }

    void receive(FileInbox receiver, Socket first, boolean direct) {
        inbox = receiver;
        firstSocket = first;
        firstDirect = direct;
        folder = DownloadFolder.get(context);
        try {
            String problem = runTransfer(pin, null, -1, 0);
            if (published > 0) completion.accept(published + "개 항목을 " +
                DownloadFolder.label(context, folder) + "에 저장했습니다." + (problem != null ? " 일부 전송 실패" : ""));
            else if (receiveApproved && problem != null) completion.accept(problem);
        } finally {
            cancel();
            discardDownload();
            if (activeFolder != null) {
                activeFolder.close();
                activeFolder = null;
            }
        }
    }

    private String send(Uri source) throws Exception {
        String name = "FW3 파일";
        try (var cursor = resolver.query(source, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (cursor != null && cursor.moveToFirst() && !cursor.isNull(0)) name = cursor.getString(0);
        }
        byte[] label = name.getBytes(StandardCharsets.UTF_8);
        try (var input = resolver.openFileDescriptor(source, "r")) {
            if (input == null) throw new IOException("선택한 파일을 열지 못했습니다.");
            long length = input.getStatSize();
            if (length >= 0) return transmit(label, input, length);
        }
        File spool = File.createTempFile("fw3-send-", ".tmp", context.getCacheDir());
        try {
            try (var input = resolver.openInputStream(source); var output = new FileOutputStream(spool)) {
                if (input == null) throw new IOException("선택한 파일을 열지 못했습니다.");
                byte[] block = new byte[128 * 1024];
                for (int count; (count = input.read(block)) >= 0;) {
                    checkpoint();
                    output.write(block, 0, count);
                }
            }
            try (var input = ParcelFileDescriptor.open(spool, ParcelFileDescriptor.MODE_READ_ONLY)) {
                return transmit(label, input, spool.length());
            }
        } finally { spool.delete(); }
    }

    private String transmit(byte[] label, ParcelFileDescriptor input, long length) {
        message("PC의 수신 승인을 기다리는 중…");
        lanOpened = false;
        String problem = runTransfer(pin, label, input.getFd(), length);
        if (cancelled) return "파일 전송을 취소했습니다.";
        return problem;
    }

    private void message(String message) { status.accept(message); }

    void observeTransfer(Runnable changed) { transferChanged = changed; }

    boolean waitForFileRetry(int attempt, Throwable problem) throws InterruptedException {
        var delays = inbox == null ? RETRY_DELAYS_MS : RECEIVE_RETRY_DELAYS_MS;
        if (route == null || attempt >= delays.length || !recoverable(problem)) return false;
        synchronized (this) {
            if (cancelled || paused) return false;
        }
        message("중계 연결이 끊겼습니다. 같은 전송에 다시 연결하고 있습니다…");
        long deadline = SystemClock.elapsedRealtime() + delays[attempt];
        synchronized (this) {
            for (long left; !cancelled && !paused && (left = deadline - SystemClock.elapsedRealtime()) > 0;)
                wait(left);
            return !cancelled && !paused;
        }
    }

    private static boolean recoverable(Throwable problem) {
        if (problem == null) return true;
        for (Throwable cause = problem; cause != null; cause = cause.getCause()) {
            if (cause instanceof SSLHandshakeException || cause instanceof SSLPeerUnverifiedException) return false;
            if (cause instanceof SocketException || cause instanceof SocketTimeoutException ||
                    cause instanceof EOFException || cause instanceof UnknownHostException || cause instanceof SSLException)
                return true;
        }
        return false;
    }

    Transport fileSocket(boolean incoming) throws Exception {
        if (route != null) {
            checkpoint();
            Socket accepted = firstSocket;
            firstSocket = null;
            var transport = new Transport(identity);
            transport.observeFileTransfer(this);
            try {
                synchronized (this) {
                    if (cancelled) throw new IOException("전송이 취소되었습니다.");
                    connections.add(transport);
                }
                transport.openFileRelay(route, pin, accepted, incoming, accepted != null && firstDirect);
                return transport;
            } catch (Exception problem) {
                closeSocket(transport);
                throw problem;
            }
        }
        Socket socket;
        if (incoming) {
            checkpoint();
            socket = firstSocket;
            firstSocket = null;
            if (socket == null) socket = inbox.acceptTransferSocket(peer);
        } else {
            socket = new Socket();
        }
        var transport = new Transport(identity);
        transport.observeFileTransfer(this);
        try {
            transport.useFileSocket(socket);
            synchronized (this) {
                if (cancelled) throw new IOException("전송이 취소되었습니다.");
                connections.add(transport);
            }
            if (!incoming) {
                final boolean maySwitch = fallback != null && !lanOpened;
                long started = SystemClock.elapsedRealtimeNanos();
                try { socket.connect(new InetSocketAddress(peer, PORT), maySwitch ? 1200 : 5000); }
                catch (java.net.ConnectException | java.net.SocketTimeoutException | java.net.NoRouteToHostException failure) {
                    if (cancelled) throw failure;
                    DeviceService.lanConnectionFailed(pin, peer, started);
                    if (!maySwitch) throw failure;
                    closeSocket(transport);
                    route = fallback;
                    return fileSocket(false);
                }
                lanOpened = true;
            }
            transport.openFileStreams();
            return transport;
        } catch (Exception problem) {
            closeSocket(transport);
            throw problem;
        }
    }

    void closeSocket(Transport socket) {
        synchronized (this) { connections.remove(socket); }
        socket.closeFileSocket();
    }

    boolean approve(String fingerprint, byte[] filename, long bytes, int count) throws Exception {
        receiveApproved = !cancelled && inbox.approve(fingerprint, filename(filename), bytes, count);
        return receiveApproved;
    }

    private static String filename(byte[] bytes) throws IOException {
        String name = StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(bytes)).toString();
        if (name.equals(".") || name.equals("..") || name.codePoints().allMatch(Character::isWhitespace) || name.indexOf('/') >= 0 ||
                name.indexOf('\\') >= 0 || name.codePoints().anyMatch(Character::isISOControl))
            throw new IOException("받을 수 없는 파일 이름입니다.");
        return name;
    }

    byte[] prefixHash(int fd, long size) throws Exception {
        var hash = MessageDigest.getInstance("SHA-256");
        byte[] block = new byte[128 * 1024];
        try (var input = new ParcelFileDescriptor.AutoCloseInputStream(ParcelFileDescriptor.fromFd(fd))) {
            for (long remaining = size; remaining > 0;) {
                checkpoint();
                int count = input.read(block, 0, (int)Math.min(remaining, block.length));
                if (count < 1) throw new IOException("이어받을 파일을 읽지 못했습니다.");
                hash.update(block, 0, count);
                remaining -= count;
            }
        }
        return hash.digest();
    }

    int createDownload(byte[] filename, byte[] id) {
        try {
            discardDownload();
            downloadName = filename(filename);
            if (folder != null) DownloadFolder.validate(context, folder);
            if (route != null) {
                File partials = new File(context.getCacheDir(), "fw3-relay-receives");
                if (!partials.isDirectory() && !partials.mkdirs()) return -1;
                byte[] scope = (pin + ":" + Transport.hex(id) + ":" + downloadName).getBytes(StandardCharsets.UTF_8);
                staging = new File(partials, Transport.hex(Transport.hash(scope)) + ".part");
                target = ParcelFileDescriptor.open(staging,
                    ParcelFileDescriptor.MODE_CREATE | ParcelFileDescriptor.MODE_READ_WRITE);
            } else if (folder != null) {
                staging = File.createTempFile("fw3-receive-", ".part", context.getCacheDir());
                target = ParcelFileDescriptor.open(staging,
                    ParcelFileDescriptor.MODE_READ_WRITE | ParcelFileDescriptor.MODE_TRUNCATE);
            } else {
                download = createMediaStoreEntry();
                if (download == null) return -1;
                target = resolver.openFileDescriptor(download, "w");
            }
            return target == null ? -1 : target.getFd();
        } catch (Exception problem) { return -1; }
    }

    private Uri createMediaStoreEntry() {
        var values = new ContentValues();
        values.put(MediaStore.Downloads.DISPLAY_NAME, downloadName);
        values.put(MediaStore.Downloads.MIME_TYPE, DownloadFolder.mime(downloadName));
        values.put(MediaStore.Downloads.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS + "/FW3 Transfer");
        values.put(MediaStore.Downloads.IS_PENDING, 1);
        return resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values);
    }

    void publishDownload() throws Exception {
        target.close();
        target = null;
        if (staging != null) {
            download = folder == null ? createMediaStoreEntry() :
                DocumentsContract.createDocument(resolver, DownloadFolder.document(folder),
                    DownloadFolder.mime(downloadName), downloadName);
            if (download == null) throw new IOException("선택한 폴더에 파일을 만들지 못했습니다.");
            try (var source = new FileInputStream(staging); var output = resolver.openOutputStream(download, "w")) {
                if (output == null) throw new IOException("선택한 폴더에 파일을 열지 못했습니다.");
                byte[] block = new byte[128 * 1024];
                for (int count; (count = source.read(block)) > 0;) {
                    checkpoint();
                    output.write(block, 0, count);
                }
            }
        }
        if (folder == null) {
            var values = new ContentValues();
            values.put(MediaStore.Downloads.IS_PENDING, 0);
            if (resolver.update(download, values, null, null) != 1)
                throw new IOException("다운로드 파일을 표시하지 못했습니다.");
        }
        if (staging != null) {
            staging.delete();
            staging = null;
        }
        download = null;
        published++;
    }

    private void discardDownload() {
        try { if (target != null) target.close(); }
        catch (IOException ignored) {}
        if (download != null) {
            try {
                if (folder == null) resolver.delete(download, null, null);
                else DocumentsContract.deleteDocument(resolver, download);
            } catch (Exception ignored) {}
        }
        if (staging != null && route == null) staging.delete();
        target = null;
        download = null;
        staging = null;
    }

    enum ControlState { unavailable, running, paused, pending }

    synchronized ControlState controlState() {
        if (cancelled || control == null) return ControlState.unavailable;
        if (control.pending != 0 || control.stopping) return ControlState.pending;
        return paused ? ControlState.paused : ControlState.running;
    }

    boolean requestControl(char command) {
        ControlLink link;
        synchronized (this) {
            link = control;
            if (link == null || controlState() == ControlState.pending || cancelled) return false;
            link.main.removeCallbacks(link.deadline);
            link.pending = command;
        }
        transferChanged.run();
        new Thread(() -> link.request(command), "FW3 file control request").start();
        return true;
    }

    void attachControl(Transport socket, boolean receiver) throws Exception {
        socket.fileTimeout(0);
        var link = new ControlLink(socket, receiver);
        synchronized (this) {
            if (cancelled) throw new IOException("전송을 취소했습니다.");
            control = link;
        }
        transferChanged.run();
        new Thread(link::read, "FW3 file control").start();
    }

    private final class ControlLink {
        private final Transport socket;
        private final boolean receiver;
        private final Handler main = new Handler(Looper.getMainLooper());
        private final Runnable deadline = this::timedOut;
        // Guarded by the transfer lock. Socket writes are serialized on this link.
        private char pending;
        private boolean stopping;

        private void timedOut() {
            boolean abort;
            synchronized (FileTransfer.this) {
                if (control != this || (pending == 0 && !stopping) || cancelled) return;
                abort = pending == 'S' || stopping;
                pending = 0;
            }
            if (abort) new Thread(FileTransfer.this::cancel, "FW3 file control timeout").start();
            else message("상대 기기가 전송 제어 요청에 응답하지 않았습니다.");
            transferChanged.run();
        }

        ControlLink(Transport socket, boolean receiver) {
            this.socket = socket;
            this.receiver = receiver;
        }

        private boolean apply(int command, boolean completesRequest) {
            synchronized (FileTransfer.this) {
                if (control != this || cancelled || stopping) return false;
                stopping = command == 'S';
                paused = command != 'R';
                if (pending == command && completesRequest) pending = 0;
                FileTransfer.this.notifyAll();
            }
            if (command == 'S') message("전송을 정지하고 있습니다…");
            else message(connectionPath + (command == 'P' ? " · 일시 정지" : " · 전송 중"));
            transferChanged.run();
            return true;
        }

        synchronized void request(char command) {
            try {
                synchronized (FileTransfer.this) {
                    if (control != this || cancelled || stopping) return;
                }
                if (!receiver || command == 'S') main.postDelayed(deadline, 4_000);
                if (receiver && !apply(command, true)) return;
                socket.writeFileCommand(receiver ? Character.toLowerCase(command) : command);
            } catch (Exception failure) {
                cancel();
            }
        }

        private synchronized boolean process(int command) throws Exception {
            synchronized (FileTransfer.this) {
                if (control != this || cancelled) return false;
                if (stopping) {
                    if (!receiver || command != 'A') return true;
                } else if (command == 'A') return false;
            }
            if (command == 'A') {
                socket.writeFileCommand('F');
                return false;
            }
            int normalized = Character.toUpperCase(command);
            if (normalized != 'P' && normalized != 'R' && normalized != 'S') return false;
            if (!apply(normalized, !receiver && Character.isUpperCase(command))) return true;
            if (receiver) {
                if (normalized == 'S') main.postDelayed(deadline, 1_000);
                socket.writeFileCommand(normalized);
            } else if (normalized == 'S') {
                socket.writeFileCommand('A');
                socket.fileTimeout(1_000);
                socket.readFileCommand();
                return false;
            } else {
                synchronized (FileTransfer.this) {
                    if (pending == 0) main.removeCallbacks(deadline);
                }
            }
            return true;
        }

        void read() {
            try {
                for (int command; (command = socket.readFileCommand()) >= 0;)
                    if (!process(command)) break;
            } catch (Exception ignored) {
                // The data socket owns the final result while the transfer is moving.
            } finally {
                main.removeCallbacks(deadline);
                boolean abort;
                synchronized (FileTransfer.this) {
                    abort = control == this && (paused || pending == 'S' || stopping);
                    if (control == this) control = null;
                }
                if (abort) cancel();
                transferChanged.run();
            }
        }
    }

    synchronized boolean isPaused() { return paused; }

    synchronized void checkpoint() throws Exception {
        while (paused && !cancelled) wait();
        if (cancelled) throw new IOException("전송을 취소했습니다.");
    }

    void cancel() {
        Transport[] sockets;
        synchronized (this) {
            if (cancelled) return;
            cancelled = true;
            sockets = connections.toArray(new Transport[0]);
            notifyAll();
        }
        for (Transport socket : sockets) closeSocket(socket);
        transferChanged.run();
    }
}
