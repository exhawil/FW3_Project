
package com.fw3.transfer.viewer;

import android.content.ContentResolver;
import android.content.Context;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;

import java.io.File;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.nio.file.DirectoryIteratorException;
import java.nio.file.Files;
import java.nio.file.NoSuchFileException;
import java.security.MessageDigest;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;

import static android.provider.DocumentsContract.Document.*;

final class FolderTransfer implements AutoCloseable {
    private static final String[] DOCUMENT_COLUMNS = {
        COLUMN_DOCUMENT_ID, COLUMN_DISPLAY_NAME, COLUMN_MIME_TYPE, COLUMN_SIZE, COLUMN_LAST_MODIFIED
    };
    private static final String[] SAVED_COLUMNS = {COLUMN_DOCUMENT_ID, COLUMN_DISPLAY_NAME, COLUMN_MIME_TYPE, COLUMN_SIZE};

    private record Source(Uri document, File temporary) {}
    private record SourceEntry(FolderManifest.EncodedEntry encoded, Uri document, File temporary) {}
    private record Directory(String id, String path) {}
    private record SavedChild(String name, boolean directory, long size) {}
    private record SavedDirectory(Uri uri, HashMap<String, SavedChild> children) {
        SavedDirectory(Uri uri) { this(uri, new HashMap<>()); }
    }

    private final ContentResolver resolver;
    private final FileTransfer job;
    private final List<FolderManifest.Entry> entries;
    private final List<Source> sources;
    private final List<FolderManifest.Entry> files;
    private final File staging;
    private final boolean incoming;
    private final String name;
    private ParcelFileDescriptor active;
    private boolean published;
    final long size;
    final ByteBuffer manifest;

    private FolderTransfer(ContentResolver resolver, FileTransfer job, List<FolderManifest.Entry> entries,
                           List<Source> sources, File staging, boolean incoming, String name, long size, ByteBuffer manifest) {
        this.resolver = resolver;
        this.job = job;
        this.entries = incoming ? entries : List.of();
        this.sources = sources;
        this.staging = staging;
        this.incoming = incoming;
        this.name = name;
        this.size = size;
        this.manifest = manifest;
        if (incoming) {
            files = new ArrayList<>();
            for (var entry : entries) if (!entry.directory()) files.add(entry);
        } else {
            files = entries;
        }
    }

    byte[] nameBytes() { return name.getBytes(StandardCharsets.UTF_8); }

    static FolderTransfer source(Context context, FileTransfer job, Uri tree) throws Exception {
        SendStaging.prepare(context.getCacheDir().toPath());
        var resolver = context.getContentResolver();
        String rootId = DocumentsContract.getTreeDocumentId(tree);
        String name;
        var root = DownloadFolder.document(tree);
        try (var cursor = job.querySendDocument(root, DOCUMENT_COLUMNS)) {
            if (cursor == null || !cursor.moveToFirst() || !MIME_TYPE_DIR.equals(cursor.getString(2)))
                throw new IOException("선택한 폴더를 열 수 없습니다.");
            name = FolderManifest.checkedName(cursor.getString(1));
        }
        File staging = null;
        try {
            var items = new ArrayList<SourceEntry>();
            var directories = new ArrayDeque<Directory>();
            var visited = new HashSet<String>();
            var identity = MessageDigest.getInstance("SHA-256");
            var metadata = ByteBuffer.allocate(2 * Long.BYTES).order(ByteOrder.LITTLE_ENDIAN);
            directories.push(new Directory(rootId, ""));
            visited.add(rootId);
            long total = 0, manifestSize = 32;
            while (!directories.isEmpty()) {
                job.checkpoint();
                var directory = directories.pop();
                Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, directory.id());
                try (var cursor = job.querySendDocument(children, DOCUMENT_COLUMNS)) {
                    if (cursor == null) throw new IOException("폴더 안의 항목을 읽을 수 없습니다.");
                    while (cursor.moveToNext()) {
                        job.checkpoint();
                        String child = FolderManifest.checkedName(cursor.getString(1));
                        String path = directory.path().isEmpty() ? child : directory.path() + "\\" + child;
                        String id = cursor.getString(0);
                        if (id == null || !visited.add(id) || items.size() >= FolderManifest.MAX_ITEMS)
                            throw new IOException("중복된 항목이 있거나 폴더 항목 수 한도를 초과했습니다.");
                        boolean isDirectory = MIME_TYPE_DIR.equals(cursor.getString(2));
                        Uri document = DocumentsContract.buildDocumentUriUsingTree(tree, id);
                        File temporary = null;
                        long length = 0;
                        byte[] fingerprint = null;
                        if (isDirectory) {
                            directories.push(new Directory(id, path));
                        } else {
                            length = cursor.isNull(3) ? -1 : cursor.getLong(3);
                            if (length < 0) {
                                try (var descriptor = job.openSendDocument(document)) {
                                    if (descriptor == null) throw new IOException("폴더 안의 파일을 열 수 없습니다.");
                                    length = descriptor.getStatSize();
                                    if (length < 0) {
                                        if (staging == null)
                                            staging = Files.createTempDirectory(context.getCacheDir().toPath(), SendStaging.TREE_PREFIX).toFile();
                                        temporary = job.stageSendSource(staging, descriptor);
                                        length = temporary.length();
                                    }
                                }
                            }
                            total = Math.addExact(total, length);
                            identity.update(document.toString().getBytes(StandardCharsets.UTF_8));
                            metadata.putLong(0, length).putLong(Long.BYTES, cursor.getLong(4));
                            identity.update(metadata.array());
                            fingerprint = Arrays.copyOf(identity.digest(), 36);
                        }
                        var entry = FolderManifest.encodedEntry(path, length, fingerprint);
                        manifestSize += entry.sizeOnWire();
                        if (manifestSize > FolderManifest.MAX_BYTES)
                            throw new IOException("폴더 목록 크기 한도를 초과했습니다.");
                        items.add(new SourceEntry(entry, document, temporary));
                    }
                }
            }
            items.sort((left, right) -> FolderManifest.comparePaths(left.encoded().name(), right.encoded().name()));
            job.checkpoint();
            var entries = new ArrayList<FolderManifest.Entry>();
            var encoded = new ArrayList<FolderManifest.EncodedEntry>(items.size());
            var files = new ArrayList<Source>();
            String previousPath = null;
            for (var item : items) {
                var entry = item.encoded();
                if (previousPath != null && FolderManifest.comparePaths(previousPath, entry.name()) == 0)
                    throw new IOException("폴더 안에 중복된 이름이 있습니다.");
                previousPath = entry.name();
                encoded.add(entry);
                if (!entry.directory()) {
                    entries.add(new FolderManifest.Entry(entry.name(), entry.size(), false));
                    files.add(new Source(item.document(), item.temporary()));
                }
            }
            byte[] rootIdentity = identity.digest(root.toString().getBytes(StandardCharsets.UTF_8));
            return new FolderTransfer(resolver, job, entries, files, staging, false, name, total,
                FolderManifest.encode(rootIdentity, encoded));
        } catch (Exception | Error problem) {
            try { removeStaging(staging); }
            catch (IOException | SecurityException cleanup) { problem.addSuppressed(cleanup); }
            throw problem;
        }
    }

    static FolderTransfer destination(Context context, FileTransfer job, Uri folder, byte[] name, byte[] id,
                                      ByteBuffer manifest, long size, String peer) throws Exception {
        if (folder == null) throw new IOException("설정에서 폴더를 저장할 위치를 선택하세요.");
        DownloadFolder.validate(context, folder);
        String label = FolderManifest.checkedName(StandardCharsets.UTF_8.newDecoder()
            .decode(ByteBuffer.wrap(name)).toString());
        if (!MessageDigest.isEqual(FolderManifest.digest(name, manifest), id))
            throw new IOException("폴더 목록의 무결성이 일치하지 않습니다.");
        var listing = FolderManifest.decode(manifest, size);
        String scope = Transport.hex(Transport.hash((peer + ":" + Transport.hex(id)).getBytes(StandardCharsets.US_ASCII)));
        var staging = new File(context.getCacheDir(), ReceiveStaging.TREE_PREFIX + scope);
        if (!staging.isDirectory() && !staging.mkdir()) throw new IOException("폴더를 임시 저장할 수 없습니다.");
        return new FolderTransfer(context.getContentResolver(), job, listing.entries(), List.of(), staging, true,
            label, size, null);
    }

    int fileCount() { return files.size(); }
    long fileSize(int index) { return files.get(index).size(); }

    int openFile(int index) throws Exception {
        job.checkpoint();
        var item = files.get(index);
        closeFile();
        job.folderItem(item.path());
        if (incoming) {
            active = ParcelFileDescriptor.open(partial(index), ParcelFileDescriptor.MODE_CREATE |
                ParcelFileDescriptor.MODE_READ_WRITE);
        } else {
            var source = sources.get(index);
            active = source.temporary() == null ? job.openSendDocument(source.document()) :
                ParcelFileDescriptor.open(source.temporary(), ParcelFileDescriptor.MODE_READ_ONLY);
            if (active == null || (active.getStatSize() >= 0 && active.getStatSize() != item.size()))
                throw new IOException("선택한 폴더의 파일이 변경되었습니다.");
        }
        return active.getFd();
    }

    void closeFile() throws IOException {
        if (active == null) return;
        var descriptor = active;
        active = null;
        descriptor.close();
    }

    String publish(Uri folder, ReceiveNames names) throws Exception {
        closeFile();
        job.checkpoint();
        var requested = names.reserve(name, true);
        var parentFolder = DownloadFolder.document(folder);
        var root = DocumentsContract.createDocument(resolver, parentFolder, MIME_TYPE_DIR, requested);
        if (root == null) throw new IOException("선택한 위치에 폴더를 만들 수 없습니다.");
        var rootId = DownloadFolder.createdDocumentId(parentFolder, root);
        if (!names.addDocument(rootId)) throw new IOException("저장 위치에서 기존 폴더를 다시 반환했습니다.");
        try {
            var directories = new HashMap<String, SavedDirectory>();
            directories.put("", new SavedDirectory(root));
            var created = new HashSet<String>();
            created.add(rootId);
            int index = 0;
            for (var entry : entries) {
                job.checkpoint();
                int separator = entry.path().lastIndexOf('\\');
                var parent = directories.get(separator < 0 ? "" : entry.path().substring(0, separator));
                String leaf = entry.path().substring(separator + 1);
                if (parent == null) throw new IOException("상위 폴더를 열 수 없습니다.");
                var destination = DocumentsContract.createDocument(resolver, parent.uri(),
                    entry.directory() ? MIME_TYPE_DIR : DownloadFolder.mime(leaf), leaf);
                if (destination == null) throw new IOException("폴더 항목을 만들 수 없습니다.");
                var id = DownloadFolder.createdDocumentId(parent.uri(), destination);
                if (names.knownDocument(id) || !created.add(id))
                    throw new IOException("저장 위치에서 기존 항목을 다시 반환했습니다.");
                parent.children().put(id, new SavedChild(leaf, entry.directory(), entry.size()));
                if (entry.directory()) {
                    directories.put(entry.path(), new SavedDirectory(destination));
                } else {
                    job.copyStagedDownload(partial(index++), destination, entry.size());
                }
            }
            for (var directory : directories.values()) verifySavedDirectory(directory);
            job.checkpoint();
        } catch (Exception | Error failure) {
            try { job.removeUnfinishedDownload(root, false); }
            catch (IOException cleanup) {
                var problem = new IOException(failure.getMessage() + "\n" + cleanup.getMessage(), failure);
                problem.addSuppressed(cleanup);
                throw problem;
            }
            throw failure;
        }
        published = true;
        String actual = DownloadFolder.savedName(resolver, root, requested);
        names.remember(actual);
        return ReceiveNames.notice(name, requested, actual, true);
    }

    private void verifySavedDirectory(SavedDirectory directory) throws Exception {
        job.checkpoint();
        var children = DocumentsContract.buildChildDocumentsUriUsingTree(directory.uri(),
            DocumentsContract.getDocumentId(directory.uri()));
        try (var cursor = resolver.query(children, SAVED_COLUMNS, null, null, null)) {
            if (cursor == null) throw new IOException("저장된 폴더 목록을 확인할 수 없습니다.");
            while (cursor.moveToNext()) {
                job.checkpoint();
                var id = cursor.getString(0);
                var expected = directory.children().remove(id);
                if (expected == null || !expected.name().equals(cursor.getString(1)) ||
                        expected.directory() != MIME_TYPE_DIR.equals(cursor.getString(2)))
                    throw new IOException("저장한 폴더 항목이 전송 목록의 이름 또는 종류와 일치하지 않습니다.");
                if (!expected.directory()) {
                    long size = cursor.isNull(3) ? -1 : cursor.getLong(3);
                    if (size >= 0) DownloadFolder.verifyFileSize(size, expected.size());
                    else job.verifySavedLength(DocumentsContract.buildDocumentUriUsingTree(directory.uri(), id),
                        size, expected.size());
                }
            }
            if (!directory.children().isEmpty())
                throw new IOException("저장된 폴더에 전송 목록의 항목이 없습니다.");
        }
    }

    private File partial(int index) { return new File(staging, index + ".part"); }

    private static void removeStaging(File staging) throws IOException {
        if (staging == null) return;
        var directory = staging.toPath();
        try (var files = Files.newDirectoryStream(directory)) {
            for (var file : files) {
                try { Files.deleteIfExists(file); }
                catch (IOException | SecurityException cleanup) {
                    android.util.Log.w("FW3File", "Could not remove a folder staging file", cleanup);
                }
            }
        } catch (NoSuchFileException missing) {
            return;
        } catch (DirectoryIteratorException cleanup) {
            throw cleanup.getCause();
        }
        Files.deleteIfExists(directory);
    }

    @Override public void close() {
        try { closeFile(); }
        catch (IOException ignored) {}
        if (!incoming || published) {
            try { removeStaging(staging); }
            catch (IOException | SecurityException cleanup) {
                android.util.Log.w("FW3File", "Could not clean folder staging", cleanup);
            }
        }
    }
}
