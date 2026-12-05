package com.fw3.transfer.viewer;

import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Context;
import android.net.Uri;
import android.os.Environment;
import android.os.ParcelFileDescriptor;
import android.provider.MediaStore;
import android.provider.OpenableColumns;
import android.provider.DocumentsContract;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.security.KeyStore;
import java.util.HashSet;
import java.util.Set;
import java.util.List;
import java.util.function.Consumer;

final class FileTransfer {
    private static final int PORT = 47639;
    private final Context context;
    private final ContentResolver resolver;
    private final KeyStore.PrivateKeyEntry identity;
    private final InetAddress peer;
    private final String pin;
    private final Consumer<String> status, completion;
    private final Set<Transport> connections = new HashSet<>();
    private FileInbox inbox;
    private Socket firstSocket;
    private volatile boolean cancelled;
    private boolean paused;
    private int published;
    private boolean receiveApproved;
    private Uri download;
    private ParcelFileDescriptor target;
    private File staging;
    private String downloadName;
    private Uri folder;

    FileTransfer(Context context, KeyStore.PrivateKeyEntry identity, InetAddress peer,
                 String pin, Consumer<String> status, Consumer<String> completion) {
        this.context = context;
        resolver = context.getContentResolver();
        this.identity = identity;
        this.peer = peer;
        this.pin = pin;
        this.status = status;
        this.completion = completion;
    }

    private native String runTransfer(String expected, byte[] filename, int fd, long size);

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

    void receive(FileInbox receiver, Socket first) {
        inbox = receiver;
        firstSocket = first;
        folder = DownloadFolder.get(context);
        try {
            String problem = runTransfer("", null, -1, 0);
            if (published > 0) completion.accept(published + "개 파일을 " +
                DownloadFolder.label(context, folder) + "에 저장했습니다." + (problem != null ? " 일부 전송 실패" : ""));
            else if (receiveApproved && problem != null) completion.accept(problem);
        } finally {
            cancel();
            discardDownload();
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
        String problem = runTransfer(pin, label, input.getFd(), length);
        if (cancelled) return "파일 전송을 취소했습니다.";
        return problem;
    }

    private void message(String message) { status.accept(message); }

    Transport fileSocket(boolean incoming) throws Exception {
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
        try {
            transport.useFileSocket(socket);
            synchronized (this) {
                if (cancelled) throw new IOException("전송이 취소되었습니다.");
                connections.add(transport);
            }
            if (!incoming) socket.connect(new InetSocketAddress(peer, PORT), 5000);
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
        if (name.isBlank() || name.equals(".") || name.equals("..") || name.indexOf('/') >= 0 ||
                name.indexOf('\\') >= 0 || name.codePoints().anyMatch(Character::isISOControl))
            throw new IOException("받을 수 없는 파일 이름입니다.");
        return name;
    }

    int createDownload(byte[] filename) {
        try {
            downloadName = filename(filename);
            if (folder != null) {
                DownloadFolder.validate(context, folder);
                staging = File.createTempFile("fw3-receive-", ".part", context.getCacheDir());
                target = ParcelFileDescriptor.open(staging,
                    ParcelFileDescriptor.MODE_READ_WRITE | ParcelFileDescriptor.MODE_TRUNCATE);
                return target.getFd();
            }
            var values = new ContentValues();
            values.put(MediaStore.Downloads.DISPLAY_NAME, downloadName);
            values.put(MediaStore.Downloads.MIME_TYPE, DownloadFolder.mime(downloadName));
            values.put(MediaStore.Downloads.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS + "/FW3 Transfer");
            values.put(MediaStore.Downloads.IS_PENDING, 1);
            download = resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values);
            if (download == null) return -1;
            target = resolver.openFileDescriptor(download, "w");
            return target == null ? -1 : target.getFd();
        } catch (Exception problem) { return -1; }
    }

    void publishDownload() throws Exception {
        target.close();
        target = null;
        if (folder != null) {
            download = DocumentsContract.createDocument(resolver, DownloadFolder.document(folder),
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
            staging.delete();
            staging = null;
        } else {
            var values = new ContentValues();
            values.put(MediaStore.Downloads.IS_PENDING, 0);
            if (resolver.update(download, values, null, null) != 1)
                throw new IOException("다운로드 파일을 표시하지 못했습니다.");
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
        if (staging != null) staging.delete();
    }

    void attachControl(Transport socket, boolean receiver) throws Exception {
        socket.fileTimeout(0);
        new Thread(() -> {
            try {
                for (int command; (command = socket.readFileCommand()) >= 0;) {
                    int normalized = Character.toUpperCase(command);
                    if (normalized != 'P' && normalized != 'R' && normalized != 'S') break;
                    if (receiver) socket.writeFileCommand(normalized);
                    if (normalized == 'S') {
                        if (receiver) {
                            socket.fileTimeout(1000);
                            if (socket.readFileCommand() == 'A') socket.writeFileCommand('F');
                        } else socket.writeFileCommand('A');
                        cancel();
                        return;
                    }
                    synchronized (this) { paused = normalized == 'P'; notifyAll(); }
                }
            } catch (Exception ignored) {
                // The data socket reports a disconnection during an active transfer.
            } finally {
                if (isPaused()) cancel();
            }
        }, "FW3 file control").start();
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
    }
}
