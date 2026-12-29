package com.fw3.transfer.viewer;

import java.nio.ByteBuffer;
import java.security.MessageDigest;

// Capture the open file, not a provider's cached entry. Exclude access time:
// reading a source must not invalidate it when the same job reconnects.
record FolderSourceStamp(long device, long inode, long size, long modifiedSeconds,
                         long modifiedNanos, long changedSeconds, long changedNanos) {
    static final int BYTES = 7 * Long.BYTES;

    void update(MessageDigest digest, ByteBuffer scratch) {
        scratch.clear();
        scratch.putLong(device).putLong(inode).putLong(size).putLong(modifiedSeconds)
            .putLong(modifiedNanos).putLong(changedSeconds).putLong(changedNanos);
        digest.update(scratch.array());
    }
}
