
package com.fw3.transfer.viewer;

import java.io.IOException;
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

    record EncodedEntry(String name, byte[] path, long size, byte[] identity) {
        boolean directory() { return identity == null; }
        int sizeOnWire() {
            return 1 + Long.BYTES + path.length + (directory() ? 0 : Long.BYTES + FILE_ID_BYTES);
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

    private static void checkPath(String path) throws IOException {
        if (path.isEmpty() || path.length() > MAX_PATH) throw invalid();
        int start = 0, separator;
        while ((separator = path.indexOf('\\', start)) >= 0) {
            checkedName(path.substring(start, separator));
            start = separator + 1;
        }
        checkedName(path.substring(start));
    }

    static EncodedEntry encodedEntry(String path, long size, byte[] identity) throws IOException {
        if (size < 0 || (identity != null && identity.length != FILE_ID_BYTES)) throw invalid();
        checkPath(path);
        return new EncodedEntry(path, path.getBytes(StandardCharsets.UTF_8), size, identity);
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

    static ByteBuffer encode(byte[] rootIdentity, List<EncodedEntry> entries) throws IOException {
        if (rootIdentity.length != DIGEST_BYTES || entries.size() > MAX_ITEMS) throw invalid();
        int length = rootIdentity.length;
        for (var item : entries) {
            int size = item.sizeOnWire();
            if (size > MAX_BYTES - length) throw invalid();
            length += size;
        }
        var output = ByteBuffer.allocateDirect(length).order(ByteOrder.LITTLE_ENDIAN);
        output.put(rootIdentity);
        for (var item : entries) {
            boolean directory = item.directory();
            output.put((byte)(directory ? 'D' : 'F')).putLong(item.path().length).put(item.path());
            if (!directory) output.putLong(item.size()).put(item.identity());
        }
        return output.flip().asReadOnlyBuffer();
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
