
package com.fw3.transfer.viewer;

import android.content.ContentResolver;
import android.content.Context;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.MessageDigest;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.TreeMap;

import static android.provider.DocumentsContract.Document.*;

final class FolderTransfer implements AutoCloseable {
    private static final String[] DOCUMENT_COLUMNS = {
        COLUMN_DOCUMENT_ID, COLUMN_DISPLAY_NAME, COLUMN_MIME_TYPE, COLUMN_SIZE, COLUMN_LAST_MODIFIED, COLUMN_FLAGS
    };

    private record Source(FolderManifest.Entry entry, Uri document, File temporary) {}
    private record Directory(String id, String path) {}

    private final ContentResolver resolver;
    private final FileTransfer job;
    private final List<FolderManifest.Entry> entries;
    private final List<Source> sources;
    private final List<FolderManifest.Entry> files = new ArrayList<>();
    private final File staging;
    private final boolean incoming;
    private final String name;
    private ParcelFileDescriptor active;
    private boolean published;
    final long size;
    final byte[] manifest;

    private FolderTransfer(ContentResolver resolver, FileTransfer job, List<FolderManifest.Entry> entries,
                           List<Source> sources, File staging, boolean incoming, String name, long size, byte[] manifest) {
        this.resolver = resolver;
        this.job = job;
        this.entries = entries;
        this.sources = sources;
        this.staging = staging;
        this.incoming = incoming;
        this.name = name;
        this.size = size;
        this.manifest = manifest;
        for (var entry : entries) if (!entry.directory()) files.add(entry);
    }

    byte[] nameBytes() { return name.getBytes(StandardCharsets.UTF_8); }

    static FolderTransfer source(Context context, FileTransfer job, Uri tree) throws Exception {
        var resolver = context.getContentResolver();
        String rootId = DocumentsContract.getTreeDocumentId(tree);
        String name;
        var root = DownloadFolder.document(tree);
        try (var cursor = resolver.query(root, DOCUMENT_COLUMNS, null, null, null)) {
            if (cursor == null || !cursor.moveToFirst() || !MIME_TYPE_DIR.equals(cursor.getString(2)))
                throw new IOException("선택한 폴더를 열 수 없습니다.");
            name = FolderManifest.checkedName(cursor.getString(1));
        }
        var staging = Files.createTempDirectory(context.getCacheDir().toPath(), "fw3-send-tree-").toFile();
        try {
            var ordered = new TreeMap<String, Source>(FolderManifest::comparePaths);
            var directories = new ArrayDeque<Directory>();
            var visited = new HashSet<String>();
            directories.push(new Directory(rootId, ""));
            visited.add(rootId);
            long total = 0, manifestSize = 32;
            while (!directories.isEmpty()) {
                job.checkpoint();
                var directory = directories.pop();
                Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, directory.id());
                try (var cursor = resolver.query(children, DOCUMENT_COLUMNS, null, null, null)) {
                    if (cursor == null) throw new IOException("폴더 안의 항목을 읽을 수 없습니다.");
                    while (cursor.moveToNext()) {
                        job.checkpoint();
                        String child = FolderManifest.checkedName(cursor.getString(1));
                        String path = directory.path().isEmpty() ? child : directory.path() + "\\" + child;
                        String id = cursor.getString(0);
                        if (id == null || !visited.add(id) || ordered.size() >= FolderManifest.MAX_ITEMS)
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
                                try (var descriptor = resolver.openFileDescriptor(document, "r")) {
                                    if (descriptor != null) length = descriptor.getStatSize();
                                }
                            }
                            if (length < 0) {
                                temporary = File.createTempFile("entry-", ".tmp", staging);
                                try (var input = resolver.openInputStream(document);
                                     var output = new FileOutputStream(temporary)) {
                                    if (input == null) throw new IOException("폴더 안의 파일을 열 수 없습니다.");
                                    byte[] block = new byte[128 * 1024];
                                    for (int count; (count = input.read(block)) != -1;) {
                                        job.checkpoint();
                                        output.write(block, 0, count);
                                    }
                                }
                                length = temporary.length();
                            }
                            total = Math.addExact(total, length);
                            var identity = MessageDigest.getInstance("SHA-256");
                            identity.update(document.toString().getBytes(StandardCharsets.UTF_8));
                            identity.update(FolderManifest.number(length));
                            identity.update(FolderManifest.number(cursor.getLong(4)));
                            fingerprint = Arrays.copyOf(identity.digest(), 36);
                        }
                        var entry = FolderManifest.entry(path, length, fingerprint);
                        manifestSize += 1L + Long.BYTES + entry.encodedPath().length + (isDirectory ? 0 : Long.BYTES + 36);
                        if (manifestSize > FolderManifest.MAX_BYTES ||
                                ordered.putIfAbsent(path, new Source(entry, document, temporary)) != null)
                            throw new IOException("중복된 이름이 있거나 폴더 목록 크기 한도를 초과했습니다.");
                    }
                }
            }
            var entries = new ArrayList<FolderManifest.Entry>(ordered.size());
            var files = new ArrayList<Source>();
            for (var source : ordered.values()) {
                entries.add(source.entry());
                if (!source.entry().directory()) files.add(source);
            }
            byte[] rootIdentity = Transport.hash(root.toString().getBytes(StandardCharsets.UTF_8));
            return new FolderTransfer(resolver, job, entries, files, staging, false, name, total,
                FolderManifest.encode(rootIdentity, entries));
        } catch (Exception problem) {
            removeStaging(staging);
            throw problem;
        }
    }

    static FolderTransfer destination(Context context, FileTransfer job, Uri folder, byte[] name, byte[] id,
                                      byte[] manifest, long size, String peer) throws Exception {
        if (folder == null) throw new IOException("설정에서 폴더를 저장할 위치를 선택하세요.");
        DownloadFolder.validate(context, folder);
        String label = FolderManifest.checkedName(StandardCharsets.UTF_8.newDecoder()
            .decode(java.nio.ByteBuffer.wrap(name)).toString());
        if (!MessageDigest.isEqual(FolderManifest.digest(name, manifest), id))
            throw new IOException("폴더 목록의 무결성이 일치하지 않습니다.");
        var listing = FolderManifest.decode(manifest, size);
        String scope = Transport.hex(Transport.hash((peer + ":" + Transport.hex(id)).getBytes(StandardCharsets.US_ASCII)));
        var staging = new File(context.getCacheDir(), "fw3-receive-tree-" + scope);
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
            active = source.temporary() == null ? resolver.openFileDescriptor(source.document(), "r") :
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

    void publish(Uri folder) throws Exception {
        closeFile();
        var root = DocumentsContract.createDocument(resolver, DownloadFolder.document(folder), MIME_TYPE_DIR, name);
        if (root == null) throw new IOException("선택한 위치에 폴더를 만들 수 없습니다.");
        try {
            var directories = new HashMap<String, Uri>();
            directories.put("", root);
            byte[] block = new byte[128 * 1024];
            int index = 0;
            for (var entry : entries) {
                job.checkpoint();
                int separator = entry.path().lastIndexOf('\\');
                Uri parent = directories.get(separator < 0 ? "" : entry.path().substring(0, separator));
                String leaf = entry.path().substring(separator + 1);
                if (parent == null) throw new IOException("상위 폴더를 열 수 없습니다.");
                var destination = DocumentsContract.createDocument(resolver, parent,
                    entry.directory() ? MIME_TYPE_DIR : DownloadFolder.mime(leaf), leaf);
                if (destination == null) throw new IOException("폴더 항목을 만들 수 없습니다.");
                if (entry.directory()) {
                    directories.put(entry.path(), destination);
                } else {
                    try (var input = new FileInputStream(partial(index++));
                         var output = resolver.openOutputStream(destination, "w")) {
                        if (output == null) throw new IOException("저장할 파일을 열 수 없습니다.");
                        for (int count; (count = input.read(block)) != -1;) {
                            job.checkpoint();
                            output.write(block, 0, count);
                        }
                    }
                }
            }
            published = true;
        } finally {
            if (!published) {
                try { DocumentsContract.deleteDocument(resolver, root); }
                catch (Exception ignored) {}
            }
        }
    }

    private File partial(int index) { return new File(staging, index + ".part"); }

    private static void removeStaging(File staging) {
        File[] files = staging.listFiles();
        if (files != null) for (File file : files) file.delete();
        staging.delete();
    }

    @Override public void close() {
        try { closeFile(); }
        catch (IOException ignored) {}
        if (!incoming || published) removeStaging(staging);
    }
}
