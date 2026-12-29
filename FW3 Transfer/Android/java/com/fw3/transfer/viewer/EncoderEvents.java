package com.fw3.transfer.viewer;

import java.io.IOException;

// One producer (MediaCodec callbacks), one socket writer. Never hold a codec
// callback on network I/O or expose a queue slot while it can be overwritten.
final class EncoderEvents<F> {
    static final class Event<F> {
        int index, offset, size, flags;
        long presentationTimeUs, readyAt;
        F format;
    }

    private final VideoDatagrams lane;
    private final Event<F>[] slots;
    private int head, count;
    private boolean signalled, waiting, closed;
    private Exception failure;

    @SuppressWarnings("unchecked")
    EncoderEvents(VideoDatagrams lane) {
        this.lane = lane;
        slots = (Event<F>[])new Event<?>[64];
        for (int i = 0; i < slots.length; ++i) slots[i] = new Event<>();
    }

    private void wake() {
        if (!waiting) return;
        if (lane != null) lane.wakeEncoder();
        else notify();
    }

    synchronized void signal() {
        signalled = true;
        wake();
    }

    synchronized void close() {
        closed = true;
        wake();
    }

    synchronized void fail(Exception error) {
        failure = error;
        close();
    }

    synchronized void offer(int index, int offset, int size, long pts, int flags, F format) {
        if (closed) return;
        if (count == slots.length) {
            fail(new IOException("화면 인코더 출력 대기열이 가득 찼습니다."));
            return;
        }
        var e = slots[(head + count) % slots.length];
        e.index = index;
        e.offset = offset;
        e.size = size;
        e.presentationTimeUs = pts;
        e.flags = flags;
        e.readyAt = System.nanoTime();
        e.format = format;
        if (++count == 1) wake();
    }

    // Return to the caller for UDP feedback, accessibility changes or timers.
    boolean next(Event<F> out, long maxMillis) throws Exception {
        synchronized (this) {
            if (hasEvent() || maxMillis <= 0) return take(out);
            waiting = true;
            if (lane == null) {
                try { wait(maxMillis); }
                finally { waiting = false; }
                return take(out);
            }
        }
        // Selector wakeup is sticky, so an offer between the check and
        // select is safe. Never hold the event monitor during socket I/O.
        try { lane.awaitEncoder(maxMillis); }
        finally { synchronized (this) { waiting = false; } }
        synchronized (this) { return take(out); }
    }

    private boolean hasEvent() { return closed || signalled || count != 0; }

    private boolean take(Event<F> out) throws Exception {
        if (failure != null) throw failure;
        if (closed) throw new IOException("화면 공유가 종료되었습니다.");
        if (signalled) {
            signalled = false;
            return false;
        }
        if (count == 0) return false;
        var e = slots[head];
        head = (head + 1) % slots.length;
        --count;
        out.index = e.index;
        out.offset = e.offset;
        out.size = e.size;
        out.presentationTimeUs = e.presentationTimeUs;
        out.flags = e.flags;
        out.readyAt = e.readyAt;
        out.format = e.format;
        e.format = null;
        return true;
    }
}
