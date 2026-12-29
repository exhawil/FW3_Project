// Isolated ISA target. Called only after CPU and OS support are checked.
#include <cstdint>
#include <cstddef>
#define XXH_INLINE_ALL
#include <xxhash.h>

namespace fw3::ast::engine {
std::uint64_t hash256(const void* p,std::size_t n,std::uint64_t seed) noexcept {
    return XXH3_64bits_withSeed(p,n,seed);
}
}
