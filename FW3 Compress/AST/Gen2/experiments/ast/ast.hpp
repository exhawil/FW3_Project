#pragma once
#include <cstdint>
#include <span>
#include "../ast-contract/recipe.hpp"

namespace fw3::ast {
using Byte = std::uint8_t;
using Bytes = std::span<const Byte>;
using Output = std::span<Byte>;
inline constexpr std::size_t referenceMinimum=160;
inline constexpr Byte defaultAnchor=0x5d;

enum class Format { unknown, zip, png, jpeg, gzip, zstd, pdf, pe, elf, bmp, wave, sqlite, utf16, compound, gif, webp, icon, psd, sgi, pcm16, stereo16, palette8, tiff, gray16, gray16be, bitmap32, bitmap24, icu, rgb8, planar8 };
enum class Kind { tiny, text, wide_text, dense, mixed, repetitive, code, numeric, pixels, binary, audio };
enum class Filter : Byte { none, split2, split4, delta1, delta2, delta4, delta8, rgb, rgba, branch, stereo, delta2be, last = delta2be };
struct Plan {
    Format format;
    Kind kind;
    Filter filter;
    unsigned sampled;
    Byte referenceAnchor=defaultAnchor;

    // Only the planner chooses a backend. The engine executes this directive.
    constexpr Recipe recipe() const noexcept {
        switch (kind) {
        case Kind::dense: return Recipe::store;
        case Kind::tiny: return Recipe::match;
        case Kind::repetitive: return Recipe::lz4;
        case Kind::binary: return Recipe::fast_code;
        case Kind::code: return Recipe::fast_code;
        case Kind::text: case Kind::wide_text: case Kind::numeric:
        case Kind::pixels: case Kind::audio: return Recipe::compact;
        case Kind::mixed:
            switch (format) {
            case Format::unknown: return Recipe::balanced;
            case Format::zip: return Recipe::sparse_search;
            case Format::jpeg: case Format::png: return Recipe::lz4;
            case Format::webp: case Format::gzip:
            case Format::zstd: return Recipe::store;
            default: return Recipe::fast_entropy;
            }
        default: return Recipe::fast_entropy;
        }
    }
};

// Pass the leading bytes of the file once. Subsequent blocks can reuse the hint.
Format identify(Bytes prefix) noexcept;
Plan analyze(Bytes block, Format hint = Format::unknown) noexcept;

// First-block decision and record-wide repeat policy for immutable input.
struct PreparedBlock {
    std::uint32_t length{};
    Recipe recipe{};
    Filter filter{};
    Byte format{};
    bool collectRepeats=true;
    MatchSeed seed{};
};
Plan prepareFirst(Bytes block,std::size_t prefix,PreparedBlock& prepared) noexcept;

// Equal sizes, disjoint buffers. Only branch also accepts identical buffers.
// No allocation or OS calls.
// The inverse needs only the filter ID, never the classifier or file name.
bool forward(Filter filter, Bytes input, Output output) noexcept;
bool inverse(Filter filter, Bytes input, Output output) noexcept;
}
