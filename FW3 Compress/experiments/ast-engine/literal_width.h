#pragma once

/* Shared by C++ tests and the pinned C decoder. rankStats[w] counts
 * codes of length tableLog + 1 - w. No second pass over literals. */
static inline int ast_wide_literals(const unsigned* rankStats, unsigned tableLog, size_t srcSize) {
    if (srcSize < 8192 || tableLog < 6 || tableLog > 11) return 0;
    /* A 12-bit lookup emits one extra symbol exactly when two code
     * lengths sum to 12. Each such pair has model probability 2^-12. */
    const unsigned mid = tableLog - 5;
    unsigned pairs = rankStats[mid] * rankStats[mid];
    for (unsigned d = 1; d < mid; ++d)
        pairs += 2 * rankStats[mid + d] * rankStats[mid - d];
    return pairs >= 512; /* at least one in eight */
}
