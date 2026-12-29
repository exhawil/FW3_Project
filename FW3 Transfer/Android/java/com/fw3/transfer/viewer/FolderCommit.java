package com.fw3.transfer.viewer;

import java.io.IOException;
import java.util.UUID;

// A provider may change the document ID at rename. Only roll back our own
// unfinished directory, never the URI returned by a successful rename.
abstract class FolderCommit<T> {
    abstract T create(String temporary) throws Exception;
    abstract String id(T item) throws IOException;
    abstract void populate(T item, String id) throws Exception;
    abstract T rename(T item, String requested) throws Exception;
    abstract String savedName(T item);
    abstract void discard(T item) throws IOException;

    final String publish(ReceiveNames names, String original) throws Exception {
        String requested = names.reserve(original, true);
        String temporary = "FW3-" + UUID.randomUUID() + ".partial";
        T pending = create(temporary);
        if (pending == null) throw new IOException("선택한 위치에 폴더를 만들 수 없습니다.");
        String initial = id(pending);
        if (!names.addDocument(initial)) throw new IOException("저장 위치에서 기존 폴더를 다시 반환했습니다.");
        T result;
        try {
            populate(pending, initial);
            result = rename(pending, requested);
            if (result == null) throw new IOException("받은 폴더의 이름을 확정하지 못했습니다.");
        } catch (Exception | Error failure) {
            try { discard(pending); }
            catch (IOException cleanup) {
                var problem = new IOException(failure.getMessage() + "\n" + cleanup.getMessage(), failure);
                problem.addSuppressed(cleanup);
                throw problem;
            }
            throw failure;
        }
        String current = id(result);
        if (!initial.equals(current) && !names.addDocument(current))
            throw new IOException("폴더 이름 변경 후 기존 항목이 반환되었습니다.");
        String actual = savedName(result);
        // A completed rename is the commit point. A stale display-name query
        // must not trigger a second delivery when the peer reconnects.
        if (actual == null || actual.trim().isEmpty() || temporary.equals(actual)) actual = requested;
        names.remember(actual);
        return ReceiveNames.notice(original, requested, actual, true);
    }
}
