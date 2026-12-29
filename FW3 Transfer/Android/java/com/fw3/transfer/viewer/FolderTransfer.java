
package com.fw3.transfer.viewer;

import android.content.ContentResolver;
import android.content.Context;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.system.Os;
import android.system.OsConstants;
import android.system.StructStat;

import java.io.File;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.nio.file.DirectoryIteratorException;
import java.nio.file.Files;
import java.nio.file.NoSuchFileException;
import java.security.MessageDigest;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.BitSet;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;

import static android.provider.DocumentsContract.Document.*;

final class FolderTransfer implements AutoCloseable {
    private static final String[] DOCUMENT_COLUMNS = {
        COLUMN_DOCUMENT_ID, COLUMN_DISPLAY_NAME, COLUMN_MIME_TYPE, COLUMN_SIZE
    };

    private static FolderSourceStamp stamp(StructStat info) throws IOException {
        if (!OsConstants.S_ISREG(info.st_mode) || info.st_size < 0)
            throw new IOException("폴더 안의 파일 정보를 확인할 수 없습니다.");
        return new FolderSourceStamp(info.st_dev, info.st_ino, info.st_size,
            info.st_mtim.tv_sec, info.st_mtim.tv_nsec, info.st_ctim.tv_sec, info.st_ctim.tv_nsec);
    }
    private record Directory(String id, String path) {}
    private record SavedChild(String name, boolean directory, long size) {}
    private record SavedDirectory(Uri uri, HashMap<String, SavedChild> children) {
        SavedDirectory(Uri uri) { this(uri, new HashMap<>()); }
    }

    private final ContentResolver resolver;
    private final FileTransfer job;
    private final List<FolderManifest.Entry> entries;
    private final List<FolderManifest.Source<Uri>> sources;
    private final List<FolderManifest.Entry> files;
    private final File staging;
    private enum Mode { SEND, RECEIVE }
    private final BitSet existing;
    private final Mode mode;
    private final String name;
    private ParcelFileDescriptor active;
    private boolean published;
    final long size;
    final ByteBuffer manifest;

    private FolderTransfer(ContentResolver resolver, FileTransfer job, List<FolderManifest.Entry> entries,
                           List<FolderManifest.Source<Uri>> sources, File staging, Mode mode, String name, long size, ByteBuffer manifest) throws Exception {
        this.resolver = resolver;
        this.job = job;
        this.mode = mode;
        boolean incoming = mode != Mode.SEND;
        this.entries = incoming ? entries : List.of();
        this.sources = sources;
        this.staging = staging;
        this.name = name;
        this.size = size;
        this.manifest = manifest;
        if (incoming) {
            files = new ArrayList<>();
            for (var entry : entries) if (!entry.directory()) files.add(entry);
            existing = ReceiveStaging.existingParts(staging, files.size(), job::checkpoint);
        } else {
            files = List.of();
            existing = null;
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
            var items = new FolderManifest.Sender<Uri>();
            var directories = new ArrayDeque<Directory>();
            var visited = new HashSet<String>();
            directories.push(new Directory(rootId, ""));
            visited.add(rootId);
            while (!directories.isEmpty()) {
                job.checkpoint();
                var directory = directories.pop();
                Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, directory.id());
                try (var cursor = job.querySendDocument(children, DOCUMENT_COLUMNS)) {
                    if (cursor == null) throw new IOException("폴더 안의 항목을 읽을 수 없습니다.");
                    while (cursor.moveToNext()) {
                        job.checkpoint();
                        String path = FolderManifest.childPath(directory.path(), cursor.getString(1));
                        String id = cursor.getString(0);
                        if (id == null || !visited.add(id) || visited.size() > FolderManifest.MAX_ITEMS + 1)
                            throw new IOException("중복된 항목이 있거나 폴더 항목 수 한도를 초과했습니다.");
                        boolean isDirectory = MIME_TYPE_DIR.equals(cursor.getString(2));
                        if (isDirectory) {
                            directories.push(new Directory(id, path));
                            items.add(path, null, null, null);
                        } else {
                            Uri document = DocumentsContract.buildDocumentUriUsingTree(tree, id);
                            File temporary = null;
                            FolderSourceStamp snapshot;
                            try (var descriptor = job.openSendDocument(document)) {
                                if (descriptor == null) throw new IOException("폴더 안의 파일을 열 수 없습니다.");
                                var info = Os.fstat(descriptor.getFileDescriptor());
                                if (!OsConstants.S_ISREG(info.st_mode)) {
                                    // A provider pipe has no stable file identity. Read it exactly once.
                                    if (staging == null)
                                        staging = Files.createTempDirectory(context.getCacheDir().toPath(), SendStaging.TREE_PREFIX).toFile();
                                    temporary = job.stageSendSource(staging, descriptor);
                                    info = Os.stat(temporary.getAbsolutePath());
                                }
                                snapshot = stamp(info);
                            }
                            if (!cursor.isNull(3) && cursor.getLong(3) >= 0 && cursor.getLong(3) != snapshot.size())
                                throw new IOException("폴더 목록을 읽는 동안 파일 크기가 변경되었습니다.");
                            items.add(path, document, temporary, snapshot);
                        }
                    }
                }
            }
            visited.clear();
            var prepared = items.finish(root.toString(), job::checkpoint);
            return new FolderTransfer(resolver, job, List.of(), prepared.files(), staging, Mode.SEND, name,
                prepared.size(), prepared.manifest());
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
        return new FolderTransfer(context.getContentResolver(), job, listing.entries(), List.of(), staging,
            Mode.RECEIVE, label, size, null);
    }

    byte[] existingParts() { return existing.toByteArray(); }
    int fileCount() { return mode == Mode.SEND ? sources.size() : files.size(); }
    long fileSize(int index) {
        return mode == Mode.SEND ? sources.get(index).stamp().size() : files.get(index).size();
    }

    int openFile(int index) throws Exception {
        job.checkpoint();
        closeFile();
        job.folderItem(mode == Mode.SEND ? sources.get(index).path() : files.get(index).path());
        if (mode != Mode.SEND) {
            var part = partial(index);
            ReceiveStaging.preparePart(part, !existing.get(index));
            active = ParcelFileDescriptor.open(part, ParcelFileDescriptor.MODE_READ_WRITE);
        } else {
            var source = sources.get(index);
            active = source.temporary() == null ? job.openSendDocument(source.document()) :
                ParcelFileDescriptor.open(source.temporary(), ParcelFileDescriptor.MODE_READ_ONLY);
            verifySource(index);
        }
        return active.getFd();
    }

    void verifySource(int index) throws Exception {
        if (active == null || !sources.get(index).stamp().equals(stamp(Os.fstat(active.getFileDescriptor()))))
            throw new IOException("선택한 폴더의 파일이 변경되었습니다.");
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
        var parentFolder = DownloadFolder.document(folder);
        var commit = new FolderCommit<Uri>() {
            @Override Uri create(String temporary) throws IOException {
                return DocumentsContract.createDocument(resolver, parentFolder, MIME_TYPE_DIR, temporary);
            }
            @Override String id(Uri item) throws IOException {
                return DownloadFolder.createdDocumentId(parentFolder, item);
            }
            @Override void populate(Uri root, String rootId) throws Exception {
                try (var cursor = resolver.query(root, new String[]{COLUMN_FLAGS, COLUMN_MIME_TYPE}, null, null, null)) {
                    if (cursor == null || !cursor.moveToFirst() || !MIME_TYPE_DIR.equals(cursor.getString(1)) ||
                            (cursor.getInt(0) & FLAG_SUPPORTS_RENAME) == 0)
                        throw new IOException("폴더 이름 변경을 지원하는 다운로드 위치를 선택하세요.");
                }
                copyAndVerify(root, rootId, names);
            }
            @Override Uri rename(Uri item, String requested) throws IOException {
                return DocumentsContract.renameDocument(resolver, item, requested);
            }
            @Override String savedName(Uri item) {
                return DownloadFolder.savedName(resolver, item, null);
            }
            @Override void discard(Uri item) throws IOException {
                job.removeUnfinishedDownload(item, false);
            }
        };
        String notice = commit.publish(names, name);
        published = true;
        return notice;
    }

    private void copyAndVerify(Uri root, String rootId, ReceiveNames names) throws Exception {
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
    }

    private void verifySavedDirectory(SavedDirectory directory) throws Exception {
        job.checkpoint();
        var children = DocumentsContract.buildChildDocumentsUriUsingTree(directory.uri(),
            DocumentsContract.getDocumentId(directory.uri()));
        try (var cursor = resolver.query(children, DOCUMENT_COLUMNS, null, null, null)) {
            if (cursor == null || cursor.getExtras().getBoolean(DocumentsContract.EXTRA_LOADING))
                throw new IOException("저장된 폴더 목록을 확인할 수 없습니다.");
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
        if (mode == Mode.SEND || published) {
            try { removeStaging(staging); }
            catch (IOException | SecurityException cleanup) {
                android.util.Log.w("FW3File", "Could not clean folder staging", cleanup);
            }
        }
    }
}
