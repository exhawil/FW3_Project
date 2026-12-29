
package com.fw3.transfer.viewer;

import java.io.IOException;
import java.io.File;
import java.security.MessageDigest;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.CharBuffer;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;

final class FolderManifest {
    static final int MAX_BYTES = 64 * 1024 * 1024, MAX_ITEMS = 250_000;
    private static final int DIGEST_BYTES = 32, FILE_ID_BYTES = 36, MAX_PATH = 32767;

    record Entry(String path, long size, boolean directory) {}

    record Source<T>(String path, T document, File temporary, FolderSourceStamp stamp) {}
    record Prepared<T>(List<Source<T>> files, long size, ByteBuffer manifest) {}
    interface Checkpoint { void check() throws Exception; }

    // Each parent came from an earlier checked directory in the traversal.
    static String childPath(String parent, String child) throws IOException {
        checkedName(child);
        if (parent.isEmpty()) return child;
        if (parent.length() + 1 + child.length() > MAX_PATH) throw invalid();
        return parent + "\\" + child;
    }

    static final class Sender<T> {
        private final ArrayList<Source<T>> items = new ArrayList<>();
        private int bytes = DIGEST_BYTES;
        private long total;

        void add(String path, T document, File temporary, FolderSourceStamp stamp) throws IOException {
            if (items.size() >= MAX_ITEMS || path.isEmpty() || path.length() > MAX_PATH ||
                (stamp != null && (document == null || stamp.size() < 0))) throw invalid();
            // checkedName has already rejected unpaired surrogates. A pair
            // contributes four UTF-8 bytes, two per UTF-16 code unit.
            int length = 1 + Long.BYTES + (stamp == null ? 0 : Long.BYTES + FILE_ID_BYTES);
            for (int i = 0; i < path.length(); i++) {
                char c = path.charAt(i);
                length += c < 128 ? 1 : c < 2048 || Character.isSurrogate(c) ? 2 : 3;
            }
            if (length > MAX_BYTES - bytes) throw new IOException("폴더 목록 크기 한도를 초과했습니다.");
            bytes += length;
            if (stamp != null) total = Math.addExact(total, stamp.size());
            items.add(new Source<>(path, document, temporary, stamp));
        }

        Prepared<T> finish(String root, Checkpoint checkpoint) throws Exception {
            checkpoint.check();
            items.sort((a, b) -> comparePaths(a.path(), b.path()));
            checkpoint.check();
            var hash = MessageDigest.getInstance("SHA-256");
            var metadata = ByteBuffer.allocate(FolderSourceStamp.BYTES).order(ByteOrder.LITTLE_ENDIAN);
            var fingerprint = new byte[FILE_ID_BYTES];
            var output = ByteBuffer.allocateDirect(bytes).order(ByteOrder.LITTLE_ENDIAN);
            output.put(hash.digest(root.getBytes(StandardCharsets.UTF_8)));
            int files = 0;
            String previous = null;
            for (int i = 0; i < items.size(); i++) {
                if ((i & 255) == 0) checkpoint.check();
                var item = items.get(i);
                if (previous != null && comparePaths(previous, item.path()) == 0)
                    throw new IOException("폴더 안에 중복된 이름이 있습니다.");
                previous = item.path();
                var path = item.path().getBytes(StandardCharsets.UTF_8);
                boolean directory = item.stamp() == null;
                output.put((byte)(directory ? 'D' : 'F')).putLong(path.length).put(path);
                if (directory) continue;
                hash.update(item.document().toString().getBytes(StandardCharsets.UTF_8));
                item.stamp().update(hash, metadata);
                hash.digest(fingerprint, 0, DIGEST_BYTES);
                output.putLong(item.stamp().size()).put(fingerprint);
                // Compact in place. Only files need an index during transmission.
                if (files != i) items.set(files, item);
                files++;
            }
            if (output.hasRemaining()) throw invalid();
            items.subList(files, items.size()).clear();
            return new Prepared<>(items, total, output.flip().asReadOnlyBuffer());
        }
    }

    record Listing(List<Entry> entries, long size) {}

    static String checkedName(String name) throws IOException {
        if (name == null || name.isEmpty() || name.length() > 255 || name.endsWith(".") || name.endsWith(" "))
            throw invalid();
        for (int index = 0; index < name.length(); ++index) {
            char ch = name.charAt(index);
            if (ch < 32 || "<>:\"/\\|?*".indexOf(ch) >= 0 || (ch >= 0x202a && ch <= 0x202e) ||
                (ch >= 0x2066 && ch <= 0x2069)) throw invalid();
            if (Character.isHighSurrogate(ch)) {
                if (++index >= name.length() || !Character.isLowSurrogate(name.charAt(index))) throw invalid();
            } else if (Character.isLowSurrogate(ch)) {
                throw invalid();
            }
        }
        String folded = name.toUpperCase(Locale.ROOT);
        if (folded.length() == 74 && folded.startsWith(".FW3-") &&
            (folded.endsWith(".PART") || folded.endsWith(".TREE"))) throw invalid();
        int dot = folded.indexOf('.');
        int end = dot < 0 ? folded.length() : dot;
        while (end > 0 && folded.charAt(end - 1) == ' ') --end;
        String stem = folded.substring(0, end);
        switch (stem) {
            case "CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$" -> throw invalid();
            default -> {
                if (stem.length() == 4 && (stem.startsWith("COM") || stem.startsWith("LPT")) &&
                    "123456789¹²³".indexOf(stem.charAt(3)) >= 0) throw invalid();
            }
        }
        return name;
    }

    static int comparePaths(String left, String right) {
        int length = Math.min(left.length(), right.length());
        for (int index = 0; index < length; ++index) {
            char a = left.charAt(index), b = right.charAt(index);
            if (a >= 'a' && a <= 'z') a -= 'a' - 'A';
            if (b >= 'a' && b <= 'z') b -= 'a' - 'A';
            if (a != b) return a - b;
        }
        return left.length() - right.length();
    }

    static byte[] number(long value) {
        return ByteBuffer.allocate(Long.BYTES).order(ByteOrder.LITTLE_ENDIAN).putLong(value).array();
    }

    static Listing decode(ByteBuffer manifest, long expected) throws IOException {
        if (manifest.remaining() < DIGEST_BYTES || manifest.remaining() > MAX_BYTES || expected < 0) throw invalid();
        var input = manifest.asReadOnlyBuffer().slice().order(ByteOrder.LITTLE_ENDIAN);
        input.position(DIGEST_BYTES);
        var decoder = StandardCharsets.UTF_8.newDecoder();
        var decoded = CharBuffer.allocate(256);
        var directories = new HashSet<String>();
        var entries = new ArrayList<Entry>();
        boolean ordered = true;
        long total = 0;
        while (input.hasRemaining()) {
            if (entries.size() >= MAX_ITEMS || input.remaining() < 1 + Long.BYTES) throw invalid();
            int kind = input.get();
            long length = input.getLong();
            if ((kind != 'D' && kind != 'F') || length < 1 || length > MAX_PATH * 4L ||
                    length > input.remaining()) throw invalid();
            int needed = (int)Math.min(length, MAX_PATH);
            if (needed > decoded.capacity())
                decoded = CharBuffer.allocate(Math.min(MAX_PATH, Math.max(needed, 2 * decoded.capacity())));
            decoded.clear();
            int limit = input.limit();
            input.limit(input.position() + (int)length);
            decoder.reset();
            if (!decoder.decode(input, decoded, true).isUnderflow() || !decoder.flush(decoded).isUnderflow())
                throw invalid();
            input.limit(limit);
            String path = decoded.flip().toString();
            long size = 0;
            if (kind == 'F') {
                if (input.remaining() < Long.BYTES + FILE_ID_BYTES) throw invalid();
                size = input.getLong();
                if (size < 0 || size > expected - total) throw invalid();
                total += size;
                input.position(input.position() + FILE_ID_BYTES);
            }
            int separator = path.lastIndexOf('\\');
            if (separator >= 0 && !directories.contains(path.substring(0, separator))) throw invalid();
            // The exact parent was already validated when its directory entry was read.
            checkedName(path.substring(separator + 1));
            if (ordered && !entries.isEmpty()) {
                int order = comparePaths(entries.get(entries.size() - 1).path(), path);
                if (order == 0) throw invalid();
                ordered = order < 0;
            }
            boolean directory = kind == 'D';
            if (directory) directories.add(path);
            entries.add(new Entry(path, size, directory));
        }
        if (total != expected) throw invalid();
        if (!ordered) {
            // Validate uniqueness without changing the order used for the file payloads.
            var sorted = entries.toArray(Entry[]::new);
            Arrays.sort(sorted, (left, right) -> comparePaths(left.path(), right.path()));
            for (int index = 1; index < sorted.length; ++index)
                if (comparePaths(sorted[index - 1].path(), sorted[index].path()) == 0) throw invalid();
        }
        return new Listing(entries, total);
    }

    static byte[] digest(byte[] name, ByteBuffer manifest) throws Exception {
        return Transport.hash(new ByteBuffer[]{ByteBuffer.wrap(number(name.length)), ByteBuffer.wrap(name),
            manifest.asReadOnlyBuffer()});
    }

    private static IOException invalid() { return new IOException("폴더 이름이나 전송 목록이 올바르지 않습니다."); }
}
