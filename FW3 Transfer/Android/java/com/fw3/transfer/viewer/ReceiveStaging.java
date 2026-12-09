package com.fw3.transfer.viewer;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.NoSuchFileException;
import java.nio.file.Path;
import java.nio.file.attribute.BasicFileAttributes;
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
