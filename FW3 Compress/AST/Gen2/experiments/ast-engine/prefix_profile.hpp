#pragma once
#include <cstddef>

// The encoder can shrink the hash table for a short frame. Keep dispatch,
// benchmark warmup and differential replay on the same set of profiles.
namespace fw3::ast::engine::detail {
constexpr bool pairedProfile(const auto& p, std::size_t n) noexcept {
    return n >= 16 && p.minMatch == 6 && p.hashLog >= 13 &&
           p.hashLog <= 15 && !p.targetLength;
}

constexpr bool compactProfile(const auto& p, std::size_t n) noexcept {
    return n >= 16 && p.minMatch == 6 && p.hashLog == 15 && p.chainLog == 13;
}
}
