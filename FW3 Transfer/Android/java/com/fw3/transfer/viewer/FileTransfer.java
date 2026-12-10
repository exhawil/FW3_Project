package com.fw3.transfer.viewer;

import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.os.CancellationSignal;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.provider.MediaStore;
import android.provider.OpenableColumns;
import android.provider.DocumentsContract;
import android.system.Os;
import android.system.OsConstants;
import android.system.StructPollfd;

import java.io.Closeable;
import java.io.EOFException;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.OutputStream;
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
import java.util.concurrent.CompletableFuture;
import java.util.function.Consumer;
import javax.net.ssl.SSLException;
import javax.net.ssl.SSLHandshakeException;
import javax.net.ssl.SSLPeerUnverifiedException;

final class FileTransfer {
    private static final int PORT = 47639;
    private static final String MEMORY_FAILURE = "메모리가 부족해 전송을 완료할 수 없습니다.";
    private static final int[] RETRY_DELAYS_MS = {750, 1500, 3000, 6000, 8000, 10000};
    private static final int[] RECEIVE_RETRY_DELAYS_MS = {100, 250, 500, 1000, 2000, 3000};
    private final Context context;
    private final ContentResolver resolver;
    private final KeyStore.PrivateKeyEntry identity;
    private final InetAddress peer;
    private final String pin;
    private final RelayRoute fallback;
    private volatile WifiDirectLink.Route directRoute;
    private boolean directFallback;
    private RelayRoute route;
    private boolean lanOpened;
    private final Consumer<String> status, completion;
    private final Set<Transport> connections = new HashSet<>();
    private FileInbox inbox;
    private Socket firstSocket;
    private boolean firstDirect;
    private volatile String connectionPath = "LAN";
    private volatile boolean cancelled;
    private CompletableFuture<Boolean> pendingApproval;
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
    // Used by the payload worker for local reads and copies.
    private byte[] fileIoBuffer;
    private String downloadName;
    private String requestedSaveName;
    private String renamedFile, renamedFolder;
    private ReceiveNames receiveNames;
    private Uri folder;
    private FolderTransfer activeFolder;
    private boolean requestedFolderLocation;
    private List<Uri> sendSources;
    private final CancellationSignal sourceCancellation = new CancellationSignal();
    private File[] sendSpools;
    private ParcelFileDescriptor documentReadWake;
    private ParcelFileDescriptor sendSource;
    private long sendSize;
    private int sentFiles;

    FileTransfer(Context context, KeyStore.PrivateKeyEntry identity, InetAddress peer,
                 String pin, Consumer<String> status, Consumer<String> completion) {
        this(context, identity, peer, pin, status, completion, null);
    }

    FileTransfer(Context context, KeyStore.PrivateKeyEntry identity, InetAddress peer,
                 String pin, Consumer<String> status, Consumer<String> completion, RelayRoute route) {
        this(context, identity, peer, pin, status, completion, route, null);
    }

    FileTransfer(Context context, KeyStore.PrivateKeyEntry identity, InetAddress peer, String pin,
                 Consumer<String> status, Consumer<String> completion, RelayRoute route, WifiDirectLink.Route direct) {
        this.directRoute = direct;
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

    private native String runReceive(String expected);
    private native String runFiles(String expected, int count);
    private native String runFolder(String expected, byte[] name, ByteBuffer manifest, long size);

    byte[] senderName() { return DeviceService.deviceName(context).getBytes(StandardCharsets.UTF_8); }

    void start(List<Uri> sources) {
        new Thread(() -> {
            String result;
            try {
                if (sources.isEmpty()) {
                    result = "보낼 파일이 없습니다.";
                } else {
                    SendStaging.prepare(context.getCacheDir().toPath());
                    sendSources = sources;
                    sendSpools = new File[sources.size()];
                    lanOpened = false;
                    String problem = runFiles(pin, sources.size());
                    if (cancelled) problem = "파일 전송을 취소했습니다.";
                    result = problem == null ? sentFiles + "개 파일을 보냈습니다." :
                        sentFiles == 0 ? problem : sentFiles + "개 보냄 · " + problem;
                }
            } catch (OutOfMemoryError exhausted) {
                result = cancelled ? "파일 전송을 취소했습니다." : MEMORY_FAILURE;
            } catch (Exception problem) {
                result = cancelled ? "파일 전송을 취소했습니다." : "파일 전송 · " + problem.getMessage();
            } finally {
                try { cancel(); }
                finally {
                    closeSendSource();
                    var copies = sendSpools;
                    sendSources = null;
                    sendSpools = null;
                    fileIoBuffer = null;
                    if (copies != null)
                        for (File spool : copies) if (spool != null) spool.delete();
                }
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
                String failure = runFolder(pin, prepared.nameBytes(), prepared.manifest, prepared.size);
                result = failure == null ? "폴더를 보냈습니다." : failure;
            } catch (OutOfMemoryError exhausted) {
                result = MEMORY_FAILURE;
            } catch (Exception problem) {
                result = "폴더 전송 · " + problem.getMessage();
            } finally {
                activeFolder = null;
                fileIoBuffer = null;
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

    void prepareFolder(byte[] name, byte[] id, ByteBuffer manifest, long size, String sender) throws Exception {
        if (activeFolder != null) activeFolder.close();
        activeFolder = FolderTransfer.destination(context, this, folder, name, id, manifest, size, sender);
    }

    int folderCount() { return activeFolder.fileCount(); }
    long folderSize(int index) { return activeFolder.fileSize(index); }
    int openFolderFile(int index) throws Exception { return activeFolder.openFile(index); }
    void closeFolderFile() throws Exception { activeFolder.closeFile(); }

    void publishFolder() throws Exception {
        String renamed = activeFolder.publish(folder, receiveNames());
        if (renamed != null) renamedFolder = renamed;
        var completed = activeFolder;
        activeFolder = null;
        published++;
        completed.close();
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
        synchronized (this) {
            if (cancelled) {
                try { first.close(); } catch (IOException ignored) {}
                return;
            }
            firstSocket = first;
            firstDirect = direct;
        }
        try (var location = DownloadFolder.acquire(context)) {
            folder = location.folder();
            receiveBatch();
        }
    }

    private void receiveBatch() {
        String problem;
        String cleanupProblem = null;
        try {
            problem = runReceive(pin);
        } catch (OutOfMemoryError exhausted) {
            problem = MEMORY_FAILURE;
        } finally {
            try { cancel(); }
            finally {
                try { discardDownload(); }
                catch (IOException cleanup) { cleanupProblem = cleanup.getMessage(); }
                finally {
                    var folderTransfer = activeFolder;
                    activeFolder = null;
                    fileIoBuffer = null;
                    if (folderTransfer != null) folderTransfer.close();
                }
            }
        }
        if (cleanupProblem != null) problem = problem == null ? cleanupProblem : problem + "\n" + cleanupProblem;
        if (published > 0) completion.accept(published + "개 항목을 " +
            DownloadFolder.label(context, folder) + "에 저장했습니다." +
            (renamedFile == null ? "" : "\n" + renamedFile) +
            (renamedFolder == null ? "" : "\n" + renamedFolder) +
            (problem == null ? "" : "\n" + problem));
        else if (problem != null && (receiveApproved || cleanupProblem != null)) completion.accept(problem);
    }

    byte[] prepareSendSource(int index) throws Exception {
        checkpoint();
        Uri source = sendSources.get(index);
        String name = "FW3 파일";
        try (var cursor = querySendDocument(source, new String[]{OpenableColumns.DISPLAY_NAME})) {
            if (cursor != null && cursor.moveToFirst() && !cursor.isNull(0)) name = cursor.getString(0);
        }
        openSendSource(index);
        if (sendSize < 0) {
            sendSpools[index] = stageSendSource(context.getCacheDir(), sendSource);
            openSendSource(index);
        }
        return name.getBytes(StandardCharsets.UTF_8);
    }

    Cursor querySendDocument(Uri uri, String[] columns) throws Exception {
        checkpoint();
        return checkSourceCancellation(resolver.query(uri, columns, null, null, null, sourceCancellation));
    }

    ParcelFileDescriptor openSendDocument(Uri uri) throws Exception {
        checkpoint();
        return checkSourceCancellation(resolver.openFileDescriptor(uri, "r", sourceCancellation));
    }

    private <T extends Closeable> T checkSourceCancellation(T handle) throws IOException {
        if (!cancelled) return handle;
        var failure = new IOException("파일 전송을 취소했습니다.");
        if (handle != null) {
            try { handle.close(); }
            catch (Exception closeFailure) { failure.addSuppressed(closeFailure); }
        }
        throw failure;
    }

    File stageSendSource(File directory, ParcelFileDescriptor descriptor) throws Exception {
        checkpoint();
        File spool = File.createTempFile(SendStaging.FILE_PREFIX, SendStaging.FILE_SUFFIX, directory);
        try {
            try (var output = new FileOutputStream(spool)) {
                readDocument(descriptor, output, -1);
            }
            checkpoint();
            return spool;
        } catch (Exception | Error problem) {
            try { java.nio.file.Files.deleteIfExists(spool.toPath()); }
            catch (IOException cleanup) { problem.addSuppressed(cleanup); }
            throw problem;
        }
    }

    private void readDocument(ParcelFileDescriptor descriptor, OutputStream output, long remaining) throws Exception {
        var block = fileIoBuffer();
        var signal = ParcelFileDescriptor.createPipe();
        try (var reader = signal[0]; var writer = signal[1]) {
            synchronized (this) {
                if (cancelled) throw new IOException("파일 전송을 취소했습니다.");
                documentReadWake = writer;
            }
            try {
                var source = new StructPollfd();
                source.fd = descriptor.getFileDescriptor();
                source.events = (short) OsConstants.POLLIN;
                var wake = new StructPollfd();
                wake.fd = reader.getFileDescriptor();
                wake.events = (short) OsConstants.POLLIN;
                var events = new StructPollfd[]{wake, source};
                for (;;) {
                    checkpoint();
                    Os.poll(events, -1);
                    checkpoint();
                    if (wake.revents != 0) throw new IOException("파일 전송을 취소했습니다.");
                    int limit = remaining < 0 ? block.length : (int)Math.min(Math.max(remaining, 1), block.length);
                    int count = Os.read(source.fd, block, 0, limit);
                    if (count == 0) {
                        descriptor.checkError();
                        if (remaining > 0) throw new IOException("저장된 파일이 전송 목록보다 짧습니다.");
                        return;
                    }
                    if (remaining == 0) throw new IOException("저장된 파일이 전송 목록보다 깁니다.");
                    if (remaining > 0) remaining -= count;
                    if (output != null) output.write(block, 0, count);
                }
            } finally {
                synchronized (this) { documentReadWake = null; }
            }
        }
    }

    int openSendSource(int index) throws Exception {
        closeSendSource();
        checkpoint();
        File spool = sendSpools[index];
        sendSource = spool == null ? openSendDocument(sendSources.get(index)) :
            ParcelFileDescriptor.open(spool, ParcelFileDescriptor.MODE_READ_ONLY);
        if (sendSource == null) throw new IOException("선택한 파일을 열지 못했습니다.");
        sendSize = sendSource.getStatSize();
        return sendSource.getFd();
    }

    int sendDescriptor() { return sendSource.getFd(); }
    long sendLength() { return sendSize; }

    void closeSendSource() {
        if (sendSource == null) return;
        try { sendSource.close(); }
        catch (IOException ignored) {}
        sendSource = null;
    }

    void sentSource(int index) {
        closeSendSource();
        sentFiles++;
        removeSendSpool(index);
    }

    void discardRejectedSources(byte[] decisions) {
        if (sendSpools == null) return;
        for (int index = 0; index < decisions.length; index++) {
            if (decisions[index] == 'N') removeSendSpool(index);
        }
    }

    private void removeSendSpool(int index) {
        File spool = sendSpools[index];
        if (spool != null && spool.delete()) sendSpools[index] = null;
    }

    void waitingForApproval() {
        fileIoBuffer = null;
        message("상대 기기의 수신 승인을 기다리는 중…");
    }

    private void message(String message) { status.accept(message); }

    void observeTransfer(Runnable changed) { transferChanged = changed; }

    boolean waitForFileRetry(int attempt, Throwable problem, boolean awaitingCompletion) throws InterruptedException {
        boolean localConfirmation = awaitingCompletion && route == null;
        boolean leaveDirect = inbox == null && directRoute != null && (peer != null || route != null);
        boolean recoverDirect = directFallback || leaveDirect;
        var delays = inbox == null && !localConfirmation && !recoverDirect ? RETRY_DELAYS_MS : RECEIVE_RETRY_DELAYS_MS;
        if ((route == null && !localConfirmation && !recoverDirect) || attempt >= delays.length || !recoverable(problem))
            return false;
        synchronized (this) {
            if (cancelled || paused) return false;
            if (leaveDirect) leaveDirectRoute();
        }
        if (inbox == null) closeSendSource();
        else try { closeDownloadTarget(); }
        catch (IOException ignored) { /* The descriptor has already been detached. */ }
        if (activeFolder != null) try { activeFolder.closeFile(); }
        catch (IOException ignored) { /* The descriptor has already been detached. */ }
        message(leaveDirect ? "Wi-Fi Direct 연결이 끊겼습니다. 같은 전송을 다른 경로로 이어갑니다…" :
            awaitingCompletion ? "상대 기기의 저장 완료를 다시 확인하고 있습니다…" :
                recoverDirect && route == null ? "일반 연결에서 같은 전송을 이어가고 있습니다…" :
                "중계 연결이 끊겼습니다. 같은 전송에 다시 연결하고 있습니다…");
        long deadline = SystemClock.elapsedRealtime() + delays[attempt];
        synchronized (this) {
            for (long left; !cancelled && !paused && (left = deadline - SystemClock.elapsedRealtime()) > 0;)
                wait(left);
            return !cancelled && !paused;
        }
    }

    private void leaveDirectRoute() {
        directRoute = null;
        directFallback = true;
    }

    private static boolean recoverable(Throwable problem) {
        if (problem == null) return true;
        boolean retryable = false;
        for (Throwable cause = problem; cause != null; cause = cause.getCause()) {
            if (cause instanceof SSLHandshakeException || cause instanceof SSLPeerUnverifiedException) return false;
            if (cause instanceof SocketException || cause instanceof SocketTimeoutException ||
                    cause instanceof EOFException || cause instanceof UnknownHostException || cause instanceof SSLException)
                retryable = true;
        }
        return retryable;
    }

    Transport fileSocket(boolean incoming, boolean allowRouteChange) throws Exception {
        var direct = incoming ? null : directRoute;
        if (direct != null) {
            var socket = new Socket();
            var transport = new Transport(identity);
            transport.observeFileTransfer(this);
            try {
                transport.useFileSocket(socket);
                synchronized (this) {
                    if (cancelled) throw new IOException("전송이 취소되었습니다.");
                    connections.add(transport);
                }
                Transport.connectWifiDirect(socket, direct, PORT);
            } catch (IOException failure) {
                closeSocket(transport);
                if (!allowRouteChange || cancelled || (peer == null && route == null)) throw failure;
                leaveDirectRoute();
                return fileSocket(false, true);
            }
            try {
                transport.markWifiDirect();
                transport.openFileStreams();
                return transport;
            } catch (Exception failure) {
                closeSocket(transport);
                throw failure;
            }
        }
        if (route != null) {
            checkpoint();
            Socket accepted = takeFirstSocket();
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
                if (accepted != null) try { accepted.close(); } catch (IOException ignored) {}
                throw problem;
            }
        }
        Socket socket;
        if (incoming) {
            checkpoint();
            socket = takeFirstSocket();
            if (socket == null) socket = inbox.acceptTransferSocket(peer, this);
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
                final boolean maySwitch = allowRouteChange && fallback != null && !lanOpened;
                long started = SystemClock.elapsedRealtimeNanos();
                try { socket.connect(new InetSocketAddress(peer, PORT), maySwitch ? 1200 : 5000); }
                catch (java.net.ConnectException | java.net.SocketTimeoutException | java.net.NoRouteToHostException failure) {
                    if (cancelled) throw failure;
                    DeviceService.lanConnectionFailed(pin, peer, started);
                    if (!maySwitch) throw failure;
                    closeSocket(transport);
                    route = fallback;
                    return fileSocket(false, true);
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

    private synchronized Socket takeFirstSocket() {
        Socket socket = firstSocket;
        firstSocket = null;
        return socket;
    }

    boolean approve(Transport transport, String fingerprint, byte[] filename, long bytes, int count) throws Exception {
        var decision = new CompletableFuture<Boolean>();
        synchronized (this) {
            if (cancelled) return false;
            pendingApproval = decision;
        }
        try {
            receiveApproved = inbox.approve(transport, fingerprint, filename(filename), bytes, count, decision) && !cancelled;
            if (receiveApproved) inbox.pruneStaging();
            return receiveApproved && !cancelled;
        } finally {
            decision.complete(false);
            synchronized (this) { pendingApproval = null; }
        }
    }

    boolean receivedCommit(String peer, byte[] token, long index, boolean folder, boolean remember) {
        if (remember) {
            inbox.rememberSaved(peer, token, index, folder);
            return true;
        }
        return inbox.previouslySaved(peer, token, index, folder);
    }

    private static String filename(byte[] bytes) throws IOException {
        String name = StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(bytes)).toString();
        if (name.equals(".") || name.equals("..") || name.codePoints().allMatch(Character::isWhitespace) || name.indexOf('/') >= 0 ||
                name.indexOf('\\') >= 0 || name.codePoints().anyMatch(Character::isISOControl))
            throw new IOException("받을 수 없는 파일 이름입니다.");
        return name;
    }

    private byte[] fileIoBuffer() {
        if (fileIoBuffer == null) fileIoBuffer = new byte[128 * 1024];
        return fileIoBuffer;
    }

    byte[] prefixHash(int fd, long size) throws Exception {
        checkpoint();
        var hash = MessageDigest.getInstance("SHA-256");
        if (size == 0) return hash.digest();
        var block = fileIoBuffer();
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

    int createDownload(byte[] filename, byte[] id) throws IOException {
        discardDownload();
        try {
            downloadName = filename(filename);
            if (folder != null) DownloadFolder.validate(context, folder);
            if (route != null) {
                File partials = new File(context.getCacheDir(), ReceiveStaging.RELAY_DIRECTORY);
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

    private ReceiveNames receiveNames() {
        if (receiveNames == null) receiveNames = DownloadFolder.names(resolver, folder);
        return receiveNames;
    }

    private Uri createMediaStoreEntry() throws IOException {
        requestedSaveName = receiveNames().reserve(downloadName, false);
        var values = new ContentValues();
        values.put(MediaStore.Downloads.DISPLAY_NAME, requestedSaveName);
        values.put(MediaStore.Downloads.MIME_TYPE, DownloadFolder.mime(downloadName));
        values.put(MediaStore.Downloads.RELATIVE_PATH, DownloadFolder.DEFAULT_PATH);
        values.put(MediaStore.Downloads.IS_PENDING, 1);
        return resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values);
    }

    void publishDownload(long expectedBytes) throws Exception {
        long savedSize = staging == null ? target.getStatSize() : -1;
        closeDownloadTarget();
        if (staging != null) {
            checkpoint();
            if (folder == null) download = createMediaStoreEntry();
            else {
                requestedSaveName = receiveNames().reserve(downloadName, false);
                var parent = DownloadFolder.document(folder);
                var created = DocumentsContract.createDocument(resolver, parent,
                    DownloadFolder.mime(downloadName), requestedSaveName);
                if (created == null) throw new IOException("선택한 폴더에 파일을 만들지 못했습니다.");
                if (!receiveNames().addDocument(DownloadFolder.createdDocumentId(parent, created)))
                    throw new IOException("저장 위치에서 기존 파일을 다시 반환했습니다.");
                download = created;
            }
            if (download == null) throw new IOException("선택한 폴더에 파일을 만들지 못했습니다.");
            copyStagedDownload(staging, download, expectedBytes);
        }
        String actual;
        if (folder == null) {
            actual = DownloadFolder.savedName(resolver, download, requestedSaveName);
        } else {
            var saved = DownloadFolder.savedDocument(resolver, download, requestedSaveName);
            actual = saved.name();
            savedSize = saved.size();
        }
        verifySavedLength(download, savedSize, expectedBytes);
        checkpoint();
        if (folder == null) {
            var values = new ContentValues();
            values.put(MediaStore.Downloads.IS_PENDING, 0);
            if (resolver.update(download, values, null, null) != 1)
                throw new IOException("다운로드 파일을 표시하지 못했습니다.");
        }
        var completedStaging = staging;
        staging = null;
        download = null;
        published++;
        if (completedStaging != null) {
            try { java.nio.file.Files.deleteIfExists(completedStaging.toPath()); }
            catch (IOException | SecurityException cleanup) {
                android.util.Log.w("FW3File", "Could not clean file staging after saving", cleanup);
            }
        }
        receiveNames().remember(actual);
        String rename = ReceiveNames.notice(downloadName, requestedSaveName, actual, false);
        if (rename != null) renamedFile = rename;
    }

    void verifySavedLength(Uri item, long reportedSize, long expectedBytes) throws Exception {
        if (reportedSize >= 0) {
            DownloadFolder.verifyFileSize(reportedSize, expectedBytes);
            return;
        }
        checkpoint();
        try (var asset = resolver.openAssetFileDescriptor(item, "r")) {
            if (asset == null) throw new IOException("저장된 파일을 확인할 수 없습니다.");
            long size = asset.getLength();
            if (size >= 0) {
                DownloadFolder.verifyFileSize(size, expectedBytes);
                return;
            }
            readDocument(asset.getParcelFileDescriptor(), null, expectedBytes);
        }
    }

    void copyStagedDownload(File staged, Uri destination, long expectedBytes) throws Exception {
        checkpoint();
        try (var source = new FileInputStream(staged)) {
            if (source.getChannel().size() != expectedBytes)
                throw new IOException("임시 파일 크기가 전송 목록과 일치하지 않습니다.");
            try (var output = resolver.openOutputStream(destination, "w")) {
                if (output == null) throw new IOException("선택한 폴더에 파일을 열지 못했습니다.");
                var block = expectedBytes > 0 ? fileIoBuffer() : null;
                for (long remaining = expectedBytes; remaining > 0;) {
                    checkpoint();
                    int count = source.read(block, 0, (int)Math.min(remaining, block.length));
                    if (count <= 0) throw new IOException("저장 중 임시 파일이 짧아졌습니다.");
                    output.write(block, 0, count);
                    remaining -= count;
                }
                if (source.read() != -1) throw new IOException("저장 중 임시 파일이 길어졌습니다.");
                checkpoint();
            }
        }
    }

    void removeUnfinishedDownload(Uri document, boolean mediaStore) throws IOException {
        boolean deleted;
        try {
            deleted = mediaStore ? resolver.delete(document, null, null) > 0 :
                DocumentsContract.deleteDocument(resolver, document);
        } catch (Exception problem) {
            throw new IOException("저장 위치에서 미완성 항목을 삭제하지 못했습니다.", problem);
        }
        if (!deleted) throw new IOException("저장 위치에서 미완성 항목을 삭제하지 못했습니다.");
    }

    private void closeDownloadTarget() throws IOException {
        var descriptor = target;
        target = null;
        if (descriptor != null) descriptor.close();
    }

    private void discardDownload() throws IOException {
        var unfinished = download;
        var temporary = staging;
        download = null;
        staging = null;
        IOException failure = null;
        try { closeDownloadTarget(); }
        catch (IOException problem) { failure = new IOException("받기 임시 파일을 닫지 못했습니다.", problem); }
        try {
            if (unfinished != null) removeUnfinishedDownload(unfinished, folder == null);
        } catch (IOException problem) {
            if (failure == null) failure = problem;
            else failure.addSuppressed(problem);
        }
        try {
            if (temporary != null && route == null) java.nio.file.Files.deleteIfExists(temporary.toPath());
        } catch (IOException | SecurityException problem) {
            var cleanup = new IOException("받기 임시 파일을 삭제하지 못했습니다.", problem);
            if (failure == null) failure = cleanup;
            else failure.addSuppressed(cleanup);
        }
        if (failure != null) throw failure;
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

    boolean isCancelled() { return cancelled; }

    void cancel() {
        Transport[] sockets;
        Socket pending;
        CompletableFuture<Boolean> decision;
        FileInbox receiver;
        synchronized (this) {
            if (cancelled) return;
            cancelled = true;
            sockets = connections.toArray(new Transport[0]);
            connections.clear();
            pending = takeFirstSocket();
            decision = pendingApproval;
            receiver = inbox;
            if (documentReadWake != null) try { documentReadWake.close(); }
            catch (IOException ignored) {}
            notifyAll();
        }
        if (decision != null) decision.complete(false);
        if (receiver != null) receiver.wakeLan();
        if (pending != null) try { pending.close(); } catch (IOException ignored) {}
        for (Transport socket : sockets) socket.close();
        if (receiver == null) {
            if (Looper.myLooper() == Looper.getMainLooper())
                new Thread(sourceCancellation::cancel, "FW3 document cancellation").start();
            else sourceCancellation.cancel();
        }
        transferChanged.run();
    }
}
