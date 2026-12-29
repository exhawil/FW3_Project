#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include "../ast-contract/recipe.hpp"

namespace fw3::ast::engine {
using Byte = std::uint8_t;
using Input = std::span<const Byte>;
using Output = std::span<Byte>;
inline constexpr std::size_t limit = 1u << 20;
inline constexpr std::size_t header = 24;

// Recipe is supplied by the upstream planner. It is not an end-user option.
// Method records what the decoder needs, independent of the encoder policy.
using fw3::ast::Recipe;
enum class Method : Byte { store, match, zstd, lz4 };
enum class Error { none, too_large, buffer, overlap, invalid, checksum, codec };
struct Result {
    Error error;
    std::size_t bytes{};
    Method method{};
    // Digest of the unframed block, valid only on success.
    std::uint64_t digest{};
    explicit operator bool() const noexcept { return error == Error::none; }
};

// One reusable instance per worker. Independent, bounded blocks. No file
// handles, worker pool, preprocessing, or caller-selected compression levels.
class Engine {
public:
    static std::uint64_t digest(Input bytes) noexcept;
    Engine();
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // Disjoint buffers. Encode requires input.size()+header bytes of space.
    // Only consume the first result.bytes bytes on success. On failure
    // destination contents are unspecified and must not be published.
    Result encode(Recipe recipe, Input input, Output destination) noexcept;
    Result decode(Input frame, Output destination) noexcept;
private:
    struct State;
    std::unique_ptr<State> state;
};
} // namespace fw3::ast::engine
