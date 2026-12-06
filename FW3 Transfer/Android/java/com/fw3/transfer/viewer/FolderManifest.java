
package com.fw3.transfer.viewer;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.TreeMap;

final class FolderManifest {
    static final int MAX_BYTES = 64 * 1024 * 1024, MAX_ITEMS = 250_000;
    private static final int DIGEST_BYTES = 32, FILE_ID_BYTES = 36, MAX_PATH = 32767;

    record Entry(String path, byte[] encodedPath, long size, byte[] identity) {
        boolean directory() { return identity == null; }
    }

    record Listing(List<Entry> entries, long size) {}

    static String checkedName(String name) throws IOException {
        if (name == null || name.isEmpty() || name.length() > 255 || name.endsWith(".") || name.endsWith(" "))
            throw invalid();
        for (int index = 0; index < name.length(); ++index) {
            char ch = name.charAt(index);
            if (ch < 32 || "<>:\"/\\|?*".indexOf(ch) >= 0 || (ch >= 0x202a && ch <= 0x202e) ||
                (ch >= 0x2066 && ch <= 0x2069)) throw invalid();
        }
        if (!StandardCharsets.UTF_8.newEncoder().canEncode(name)) throw invalid();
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

    static Entry entry(String path, long size, byte[] identity) throws IOException {
        if (path.isEmpty() || path.length() > MAX_PATH || size < 0 ||
                (identity != null && identity.length != FILE_ID_BYTES)) throw invalid();
        int start = 0, separator;
        while ((separator = path.indexOf('\\', start)) >= 0) {
            checkedName(path.substring(start, separator));
            start = separator + 1;
        }
        checkedName(path.substring(start));
        return new Entry(path, path.getBytes(StandardCharsets.UTF_8), size, identity);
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

    static byte[] encode(byte[] rootIdentity, List<Entry> entries) throws IOException {
        if (rootIdentity.length != DIGEST_BYTES || entries.size() > MAX_ITEMS) throw invalid();
        var output = new ByteArrayOutputStream();
        output.write(rootIdentity, 0, rootIdentity.length);
        for (var item : entries) {
            if (item.encodedPath().length > MAX_BYTES - output.size() - 1 - Long.BYTES -
                    (item.directory() ? 0 : Long.BYTES + FILE_ID_BYTES)) throw invalid();
            output.write(item.directory() ? 'D' : 'F');
            output.write(number(item.encodedPath().length), 0, Long.BYTES);
            output.write(item.encodedPath(), 0, item.encodedPath().length);
            if (!item.directory()) {
                output.write(number(item.size()), 0, Long.BYTES);
                output.write(item.identity(), 0, item.identity().length);
            }
        }
        return output.toByteArray();
    }

    static Listing decode(byte[] manifest, long expected) throws IOException {
        if (manifest.length < DIGEST_BYTES || manifest.length > MAX_BYTES || expected < 0) throw invalid();
        var input = ByteBuffer.wrap(manifest).order(ByteOrder.LITTLE_ENDIAN);
        input.position(DIGEST_BYTES);
        var decoder = StandardCharsets.UTF_8.newDecoder();
        var paths = new TreeMap<String, Entry>(FolderManifest::comparePaths);
        var entries = new ArrayList<Entry>();
        long total = 0;
        while (input.hasRemaining()) {
            if (entries.size() >= MAX_ITEMS || input.remaining() < 1 + Long.BYTES) throw invalid();
            int kind = input.get();
            long length = input.getLong();
            if ((kind != 'D' && kind != 'F') || length < 1 || length > MAX_PATH * 4L ||
                    length > input.remaining()) throw invalid();
            var encoded = input.slice();
            encoded.limit((int)length);
            String path = decoder.decode(encoded).toString();
            input.position(input.position() + (int)length);
            long size = 0;
            byte[] identity = null;
            if (kind == 'F') {
                if (input.remaining() < Long.BYTES + FILE_ID_BYTES) throw invalid();
                size = input.getLong();
                if (size < 0 || size > expected - total) throw invalid();
                total += size;
                identity = new byte[FILE_ID_BYTES];
                input.get(identity);
            }
            int separator = path.lastIndexOf('\\');
            if (separator >= 0) {
                String name = path.substring(0, separator);
                Entry parent = paths.get(name);
                if (parent == null || !parent.directory() || !parent.path().equals(name)) throw invalid();
            }
            var item = entry(path, size, identity);
            if (paths.putIfAbsent(path, item) != null) throw invalid();
            entries.add(item);
        }
        if (total != expected) throw invalid();
        return new Listing(entries, total);
    }

    static byte[] digest(byte[] name, byte[] manifest) throws Exception {
        var hash = MessageDigest.getInstance("SHA-256");
        hash.update(number(name.length));
        hash.update(name);
        return hash.digest(manifest);
    }

    private static IOException invalid() { return new IOException("폴더 이름이나 전송 목록이 올바르지 않습니다."); }
}
