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

// Bound to one contiguous record. Completed blocks must stay immutable
// until finish(). An unreported suffix uses the ordinary digest.
class RecordDigest {
    friend class Engine;
    Input record;
    std::size_t done=0;
    std::uint64_t state[8];
    bool accepts(Input block) const noexcept;
    std::uint64_t append(Input block,Output target={},bool restore=false) noexcept;
public:
    explicit RecordDigest(Input bytes) noexcept : record(bytes) {}
    // Report a full, non-final block after its original bytes are available.
    // A transform or reference may have made the codec operate on other data.
    void includeCompleted(Input block) noexcept;
    std::uint64_t finish() const noexcept;
};

// One reusable instance per worker. Independent, bounded blocks. No file
// handles, worker pool, preprocessing, or caller-selected compression levels.
class Engine {
public:
    static std::uint64_t digest(Input bytes) noexcept;
    // Estimated concurrent writers of independent in-memory records.
    // This affects cache use only. It never starts workers or changes bytes.
    explicit Engine(unsigned parallelGroups=1);
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // Disjoint buffers. Encode requires input.size()+header bytes of space.
    // Only consume the first result.bytes bytes on success. On failure
    // destination contents are unspecified and must not be published.
    Result encode(Recipe recipe, Input input, Output destination,
                  const MatchSeed* seed=nullptr,std::span<const Repeat> repeats={},
                  RecordDigest* record=nullptr) noexcept;
    // Optional local matches from the existing reference scan of an
    // unfiltered balanced block. Positions refer to the remaining literals.
    static constexpr std::size_t localMinimum=128*1024;
    Result encodeBalanced(Input input,Output destination,std::span<const Repeat> candidates,
                          std::size_t covered,RecordDigest* record=nullptr) noexcept;
    Result decode(Input frame, Output destination,RecordDigest* record=nullptr) noexcept;
private:
    struct State;
    std::unique_ptr<State> state;
};
} // namespace fw3::ast::engine
