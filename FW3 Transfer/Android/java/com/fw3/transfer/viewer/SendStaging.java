package com.fw3.transfer.viewer;

import java.io.IOException;
import java.nio.file.DirectoryIteratorException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.regex.Pattern;
import static java.nio.file.LinkOption.NOFOLLOW_LINKS;

final class SendStaging {
    static final String FILE_PREFIX = "fw3-send-";
    static final String TREE_PREFIX = "fw3-send-tree-";
    static final String FILE_SUFFIX = ".tmp";
    private static final Pattern FILE = Pattern.compile(FILE_PREFIX + "-?[0-9]+" + Pattern.quote(FILE_SUFFIX));
    private static final Pattern TREE = Pattern.compile(TREE_PREFIX + "-?[0-9]+");
    private static boolean checked;

    static synchronized void prepare(Path cache) {
        if (checked) return;
        // Every send calls this before it creates staging files, so only an earlier process can own these.
        checked = true;
        try (var items = Files.newDirectoryStream(cache, "fw3-send-*")) {
            for (var item : items) {
                try {
                    var name = item.getFileName().toString();
                    if (FILE.matcher(name).matches() && Files.isRegularFile(item, NOFOLLOW_LINKS))
                        Files.deleteIfExists(item);
                    else if (TREE.matcher(name).matches() && Files.isDirectory(item, NOFOLLOW_LINKS))
                        removeFolder(item);
                } catch (IOException | DirectoryIteratorException failure) {
                    android.util.Log.w("FW3File", "Could not remove an abandoned send copy", failure);
                }
            }
        } catch (IOException | DirectoryIteratorException failure) {
            android.util.Log.w("FW3File", "Could not scan abandoned send copies", failure);
        }
    }

    private static void removeFolder(Path folder) throws IOException {
        boolean emptyAfterCleanup = true;
        try (var children = Files.newDirectoryStream(folder)) {
            for (var child : children) {
                if (FILE.matcher(child.getFileName().toString()).matches() &&
                    Files.isRegularFile(child, NOFOLLOW_LINKS)) Files.deleteIfExists(child);
                else emptyAfterCleanup = false;
            }
        }
        if (emptyAfterCleanup) Files.deleteIfExists(folder);
    }
}
