package com.fw3.transfer.viewer;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Locale;

final class ReceiveNames {
    private final HashSet<String> used = new HashSet<>();
    private final HashSet<String> documents = new HashSet<>();
    private final HashMap<String, Integer> nextSuffix = new HashMap<>();

    static String notice(String original, String requested, String actual, boolean directory) {
        if (actual.equals(original)) return null;
        int dot = directory ? -1 : original.lastIndexOf('.');
        var stem = dot > 0 ? original.substring(0, dot) : original;
        var extension = dot > 0 ? original.substring(dot) : "";
        boolean duplicate = !original.equals(requested) ||
            (actual.length() > stem.length() + extension.length() && actual.startsWith(stem) &&
             actual.endsWith(extension) && actual.substring(stem.length(), actual.length() - extension.length())
                 .matches(" ?\\([0-9]+\\)|_[0-9]+"));
        if (!duplicate) return "저장된 이름 · " + actual;
        return (directory ? "받은 폴더 이름이 중복되어 폴더 이름을 변경하였습니다 · " :
                            "받은 파일 이름이 중복되어 파일 이름을 변경하였습니다 · ") + actual;
    }

    void remember(String name) { used.add(name.toLowerCase(Locale.ROOT)); }
    boolean addDocument(String id) { return documents.add(id); }
    boolean knownDocument(String id) { return documents.contains(id); }

    String reserve(String requested, boolean directory) throws IOException {
        var key = requested.toLowerCase(Locale.ROOT);
        if (used.add(key)) return requested;
        int dot = directory ? -1 : requested.lastIndexOf('.');
        var extension = dot > 0 ? requested.substring(dot) : "";
        var stem = dot > 0 ? requested.substring(0, dot) : requested;
        for (int suffix = nextSuffix.getOrDefault(key, 2); suffix < Integer.MAX_VALUE; ++suffix) {
            var number = "_" + suffix;
            var ending = number + extension;
            if (ending.getBytes(StandardCharsets.UTF_8).length >= 255) ending = number;
            var candidate = fit(stem, 255 - ending.getBytes(StandardCharsets.UTF_8).length) + ending;
            if (used.add(candidate.toLowerCase(Locale.ROOT))) {
                nextSuffix.put(key, suffix + 1);
                return candidate;
            }
        }
        throw new IOException("받은 파일에 사용할 이름을 찾을 수 없습니다.");
    }

    private static String fit(String name, int limit) {
        int offset = 0;
        while (offset < name.length()) {
            int point = name.codePointAt(offset);
            int count = point < 0x80 ? 1 : point < 0x800 ? 2 : point < 0x10000 ? 3 : 4;
            if (count > limit) break;
            limit -= count;
            offset += Character.charCount(point);
        }
        return name.substring(0, offset);
    }
}
