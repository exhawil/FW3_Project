#pragma once
// Private tag 218. A stock three-byte raw literal header has a low
// nibble of 12. Its 20-bit size cannot set bit 23 for blocks <=128 KiB.
// Reuse that impossible range. Bit 22 is the wide raw flag.
#define WIDE_MARK 0x80000Cu
#define WIDE_RAW  0x400000u
#define WIDE_LEN  0x3FFFF0u
#ifdef __cplusplus
extern "C" {
#endif
extern __declspec(thread) unsigned wideChoice;
#ifdef __cplusplus
}
#endif
static inline unsigned useWideBlock(size_t bytes){
#ifdef WIDE_DEFER
    return bytes>=2048;
#else
#ifdef WIDE_FIXED
    const unsigned choice=WIDE_FIXED;
#else
    const unsigned choice=wideChoice;
#endif
    return bytes>=(size_t)(1024u<<(choice&3));
#endif
}
