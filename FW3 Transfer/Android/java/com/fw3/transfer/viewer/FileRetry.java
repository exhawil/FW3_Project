package com.fw3.transfer.viewer;

import java.io.EOFException;
import java.net.SocketException;
import java.net.SocketTimeoutException;
import java.net.UnknownHostException;
import javax.net.ssl.SSLException;
import javax.net.ssl.SSLHandshakeException;
import javax.net.ssl.SSLPeerUnverifiedException;

final class FileRetry {
    private FileRetry() {}
    private static final int[] RETRY_DELAYS_MS = {750, 1500, 3000, 6000, 8000, 10000};
    private static final int[] RECEIVE_RETRY_DELAYS_MS = {100, 250, 500, 1000, 2000, 3000};

    // Called only inside an approved transfer. A LAN disconnect gets a single
    // immediate retry. A lost storage acknowledgement retains its longer window.
    static int delay(int attempt, Throwable problem, boolean receiving, boolean relay,
                     boolean recoverDirect, boolean awaitingCompletion) {
        if (attempt < 0 || !recoverable(problem)) return -1;
        if (!relay && !recoverDirect && !awaitingCompletion) return attempt == 0 ? 0 : -1;
        int[] delays = relay && !receiving && !recoverDirect ? RETRY_DELAYS_MS : RECEIVE_RETRY_DELAYS_MS;
        return attempt < delays.length ? delays[attempt] : -1;
    }

    private static boolean recoverable(Throwable problem) {
        if (problem == null) return true;
        boolean retryable = false;
        for (Throwable cause = problem; cause != null; cause = cause.getCause()) {
            if (cause instanceof SSLHandshakeException || cause instanceof SSLPeerUnverifiedException) return false;
            if (cause instanceof SocketException || cause instanceof SocketTimeoutException ||
                    cause instanceof EOFException || cause instanceof UnknownHostException || cause instanceof SSLException)
                retryable = true;
        }
        return retryable;
    }
}
