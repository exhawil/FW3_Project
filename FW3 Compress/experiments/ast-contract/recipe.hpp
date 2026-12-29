#pragma once
#include <cstdint>

namespace fw3::ast {
enum class Recipe : std::uint8_t {
    store, match, fast_entropy, entropy, lz4, compact, balanced, fast_code, sparse_search
};
}
