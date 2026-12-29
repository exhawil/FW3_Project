package com.fw3.transfer.viewer;

import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.NoSuchFileException;
import java.nio.file.Path;
import java.nio.file.attribute.BasicFileAttributes;
import java.util.BitSet;
import java.util.concurrent.TimeUnit;
import java.util.regex.Pattern;
import static java.nio.file.LinkOption.NOFOLLOW_LINKS;

final class ReceiveStaging {
    static final String RELAY_DIRECTORY = "fw3-relay-receives";
    static final String TREE_PREFIX = "fw3-receive-tree-";
    private static final long RETENTION = TimeUnit.DAYS.toMillis(7);
    private static final Pattern RELAY_FILE = Pattern.compile("[0-9a-f]{64}\\.part");
    private static final Pattern TREE = Pattern.compile(TREE_PREFIX + "[0-9a-f]{64}");
    private static final Pattern TREE_PART = Pattern.compile("[0-9]+\\.part");
    private static final Pattern LAN_FILE = Pattern.compile("fw3-receive--?[0-9]+\\.part");

    static boolean prepareTree(File folder) throws IOException {
        if (folder.mkdir()) return true;
        if (!Files.isDirectory(folder.toPath(), NOFOLLOW_LINKS))
            throw new IOException("폴더를 임시 저장할 수 없습니다.");
        return false;
    }

    // The staging directory is flat, even for deeply nested incoming trees.
    // A missing bit permits exclusive creation only, never reuse of a later arrival.
    static BitSet existingParts(File folder, int count, FolderManifest.Checkpoint checkpoint) throws Exception {
        if (prepareTree(folder) || count == 0) return new BitSet();
        var result = new BitSet(count);
        try (var parts = Files.newDirectoryStream(folder.toPath())) {
            int seen = 0;
            for (var part : parts) {
                if ((seen++ & 127) == 0) checkpoint.check();
                String name = part.getFileName().toString();
                int digits = name.length() - 5;
                if (digits < 1 || digits > 6 || !name.endsWith(".part") ||
                    (digits > 1 && name.charAt(0) == '0')) continue;
                int index = 0;
                for (int i = 0; i < digits; i++) {
                    int digit = name.charAt(i) - '0';
                    if (digit < 0 || digit > 9) { index = count; break; }
                    index = 10 * index + digit;
                }
                if (index < count) result.set(index);
            }
        }
        return result;
    }

    static void preparePart(File part, boolean fresh) throws IOException {
        if (part.createNewFile()) return;
        if (fresh || !Files.isRegularFile(part.toPath(), NOFOLLOW_LINKS))
            throw new IOException("임시 저장 파일이 예상한 상태와 다릅니다.");
    }

    static void prune(Path cache, long now) throws IOException {
        long cutoff = now - RETENTION;
        var relay = cache.resolve(RELAY_DIRECTORY);
        if (Files.isDirectory(relay, NOFOLLOW_LINKS)) {
            try (var files = Files.newDirectoryStream(relay)) {
                for (var file : files)
                    if (matches(file, RELAY_FILE) && oldFile(file, cutoff)) Files.deleteIfExists(file);
            }
        }
        try (var items = Files.newDirectoryStream(cache, "fw3-receive-*")) {
            for (var item : items) {
                if (matches(item, TREE)) pruneTree(item, cutoff);
                else if (matches(item, LAN_FILE) && oldFile(item, cutoff)) Files.deleteIfExists(item);
            }
        }
    }

    private static void pruneTree(Path tree, long cutoff) throws IOException {
        var info = attributes(tree);
        if (info == null || !info.isDirectory() || info.lastModifiedTime().toMillis() >= cutoff) return;
        try (var parts = Files.newDirectoryStream(tree)) {
            for (var part : parts)
                if (!matches(part, TREE_PART) || !oldFile(part, cutoff)) return;
        }
        try (var parts = Files.newDirectoryStream(tree)) {
            for (var part : parts)
                if (matches(part, TREE_PART) && oldFile(part, cutoff)) Files.deleteIfExists(part);
        }
        Files.deleteIfExists(tree);
    }

    private static boolean matches(Path item, Pattern pattern) {
        return pattern.matcher(item.getFileName().toString()).matches();
    }

    private static boolean oldFile(Path file, long cutoff) throws IOException {
        var info = attributes(file);
        return info != null && info.isRegularFile() && info.lastModifiedTime().toMillis() < cutoff;
    }

    private static BasicFileAttributes attributes(Path path) throws IOException {
        try { return Files.readAttributes(path, BasicFileAttributes.class, NOFOLLOW_LINKS); }
        catch (NoSuchFileException missing) { return null; }
    }
}
