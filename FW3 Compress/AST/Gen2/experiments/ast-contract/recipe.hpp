#pragma once
#include <cstdint>

namespace fw3::ast {
// Native first four bytes of the immutable, unfiltered input. A hint only:
// the match finder still verifies the candidate against the source.
struct MatchSeed { std::uint32_t word; };
// Absolute byte positions within the exact buffer supplied to encode().
// A source must precede its destination. Periodic matches can overlap.
struct Repeat { std::uint32_t source, destination, length; };
inline constexpr unsigned repeatLimit=2048;
enum class Recipe : std::uint8_t {
    store, match, fast_entropy, entropy, lz4, compact, balanced, fast_code, sparse_search
};
}
