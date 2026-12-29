package com.fw3.transfer.viewer;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;

final class FolderCommitTest extends FolderCommit<Path> {
    enum Scenario { NORMAL, SAME_ID, STALE_NAME, CANCEL, FAILED_RENAME, EXISTING_ROOT, EXISTING_RESULT, FAILED_CLEANUP }
    final Path dir;
    final Scenario test;
    Path pending;
    boolean discarded, verified;

    FolderCommitTest(Path dir, Scenario test) { this.dir = dir; this.test = test; }
    static void check(boolean value) { if (!value) throw new AssertionError(); }
    @Override Path create(String temporary) throws Exception {
        check(temporary.endsWith(".partial"));
        pending = test == Scenario.EXISTING_ROOT ? dir.resolve("Work") : Files.createDirectory(dir.resolve(temporary));
        return pending;
    }
    @Override String id(Path item) { return test == Scenario.SAME_ID ? "stable" : item.toString(); }
    @Override void populate(Path root, String id) throws Exception {
        check(root.equals(pending) && !Files.exists(dir.resolve("Work_2")));
        Files.writeString(root.resolve("data"),"new");
        if (test == Scenario.CANCEL || test == Scenario.FAILED_CLEANUP) throw new IOException("cancel");
        check(Files.readString(root.resolve("data")).equals("new"));
        verified = true;
    }
    @Override Path rename(Path item, String requested) throws Exception {
        check(verified && requested.equals("Work_2"));
        if (test == Scenario.FAILED_RENAME) return null;
        if (test == Scenario.EXISTING_RESULT) return dir.resolve("Work");
        return Files.move(item,dir.resolve(requested));
    }
    @Override String savedName(Path item) { return test == Scenario.STALE_NAME ? pending.getFileName().toString() : item.getFileName().toString(); }
    @Override void discard(Path item) throws IOException {
        check(item.equals(pending) && !item.equals(dir.resolve("Work")));
        discarded = true;
        if (test == Scenario.FAILED_CLEANUP) throw new IOException("cleanup");
        Files.delete(item.resolve("data"));
        Files.delete(item);
    }
    static void run() throws Exception {
        for (var test : Scenario.values()) {
            var dir = Files.createTempDirectory("fw3-commit-");
            var old = Files.createDirectory(dir.resolve("Work"));
            var target = dir.resolve("Work_2");
            var job = new FolderCommitTest(dir,test);
            try {
                Files.writeString(old.resolve("data"),"original");
                var names = new ReceiveNames();
                names.remember("Work");
                names.addDocument(old.toString());
                boolean success = test == Scenario.NORMAL || test == Scenario.SAME_ID || test == Scenario.STALE_NAME;
                try {
                    String notice = job.publish(names,"Work");
                    check(success && notice.contains("Work_2") && names.knownDocument(job.id(target)));
                    check(Files.readString(target.resolve("data")).equals("new"));
                } catch (IOException e) {
                    check(!success && !Files.exists(target));
                    if (test == Scenario.FAILED_CLEANUP)
                        check(e.getSuppressed().length == 1 && e.getMessage().contains("cleanup"));
                }
                check(Files.readString(old.resolve("data")).equals("original"));
                check(job.discarded == (test == Scenario.CANCEL || test == Scenario.FAILED_RENAME ||
                    test == Scenario.FAILED_CLEANUP));
                if (success || test == Scenario.CANCEL || test == Scenario.FAILED_RENAME)
                    check(!Files.exists(job.pending));
            } finally {
                try (var paths = Files.walk(dir)) {
                    for (Path path : paths.sorted(java.util.Comparator.reverseOrder()).toList()) Files.delete(path);
                }
            }
        }
        System.out.println("PASS folder publication, 8 cases including conflicting IDs and failed rollback");
    }
}
