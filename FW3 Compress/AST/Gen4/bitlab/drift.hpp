#pragma once
#include "bits.hpp"
#include <memory>
namespace g4 {
constexpr u32 tracks=frameBits/1024;
struct Likely {u32 distance=0,excess=0,score=0;};
struct Offset {u32 lag=0;int strength=0;};
constexpr u32 localBins=frameBits/16384;
struct PathMap {Likely initial{},local[localBins]{};Offset track[tracks]{};};
struct DriftBatch {
    struct State;
    std::unique_ptr<State> active;
    explicit DriftBatch(std::span<const Tape *const> src);
    ~DriftBatch();
    void finish(std::span<PathMap> out);
};
void findDrift(std::span<const Tape> src,PathMap *map);
}
