#pragma once
namespace finder {
// Only the research harness changes mode, between completed worker pools.
enum Mode : unsigned { reference, stride3, stride4, dense, compact, balanced,
                       priced, pricedFast, pricedDense, parallelProbe, adaptiveProbe,
                       vectorProbe, adaptiveVector, splitIndex, sprint, skipProbe, sparseProbe,
                       lookahead, parallelPair, pipelinedPair, delayedProbe,
                       shortCopy, packedSeq, packedShort, symbolLookup, countTwo, countFour,
                       nativeCount, smallTable, pairCount, extraBits, splitBits, pairedBits,
                       boundedBits, boundedPair, boundedNative, sharedWord, sharedCheck, sharedIndex,
                       reverseWord, reverseGuard, reverseClamp,
                       validBranch, validPair, localFallback, earlySkip, fourStep, fourSkip,
                       onlyStart, onlyEnd, noInterior, twiceHash, quadHash, eightHash,
                       halfHash, halfShort, halfFour, longerKey, longestKey, longerTwice,
                       fastSeven, compactEight, fastEight,
                       longStride, sparseStride, denseStride,
                       onceStride, onceTight, onceWide,
                       rareShort, fewShort, protectShort,
                       tile16, tile64, tile256, restore64,
                       largeRestore, tieredRestore, denseRestore,
                       balanced256, balanced128, repeat128, repeatTiered, repeat64,
                       localHalf, localQuarter, local15, local16, local17, jumpPair, variants };
// The caller has validated the spans and the 1 MiB input limit. Use only
// their count, without sampling or walking the source again.
constexpr int balancedAdjustment(unsigned mode,unsigned bytes,unsigned spans) {
    if(mode==balanced256)return -1;
    if(mode==balanced128)return -2;
    if(bytes<128*1024 || spans*2048<bytes)return 0;
    if(mode==repeat128)return -2;
    if(mode==repeatTiered)return spans*1024>=bytes ? -2 : -1;
    if(mode==repeat64)return -3;
    return 0;
}
// Zero keeps the balanced matcher. Otherwise return the single-table hash
// width for gaps between validated, predominantly local repeat commands.
constexpr unsigned gapHashLog(unsigned mode,unsigned bytes,unsigned spans,unsigned covered,unsigned distant) {
    if(mode<localHalf || mode>local17 || bytes<128*1024 ||
       spans*2048<bytes || distant*4>spans ||
       covered*(mode==localHalf ? 2u : 4u)<bytes)return 0;
    return mode<=localQuarter ? 14u : 14u+mode-localQuarter;
}
// The matcher observes only bytes and commands already emitted in this block.
// An occasional long match should not hide a dense cluster of short matches.
constexpr unsigned feedbackStride(Mode mode,unsigned bytes,unsigned literals,unsigned commands) {
    const auto matched=bytes-literals;
    const bool longRuns=matched>=commands*20 && matched*4>=bytes*3;
    const bool sparse=matched*4<bytes;
    if(mode==longStride)return longRuns?5:3;
    if(sparse)return 6;
    if(longRuns)return 4;
    if(mode==denseStride && matched<commands*9 && matched*2>=bytes)return 2;
    return 3;
}
// A sampled short command is one an eight-byte key may fail to find.
constexpr bool allowWide(Mode mode,unsigned shorts,unsigned samples) {
    return samples>=8 && shorts*(mode==fewShort?4u:8u)<=samples;
}
constexpr int hashAdjustment(unsigned v) {
    if(v==longerTwice)return 1;
    if(v>=halfHash && v<=halfFour)return -1;
    return v>=twiceHash && v<=eightHash ? int(v-twiceHash+1) : 0;
}
unsigned currentMode() noexcept;
bool verifySymbols();
bool verifyBits();
// Estimated FSE symbol costs from the compact audit, rounded to 10 bits.
// Only short non-rep hash hits are screened. A four-byte hit must save
// more than the sequence cost plus its offset's floor(log2(distance+3)).
constexpr unsigned distanceLimit(unsigned margin) {
    constexpr unsigned literalBits=6, sequenceBits=10;
    return (1u<<(4*literalBits-sequenceBits-margin))-3;
}
void select(unsigned mode) noexcept;
void beginAudit() noexcept;
void endAudit() noexcept;
}
