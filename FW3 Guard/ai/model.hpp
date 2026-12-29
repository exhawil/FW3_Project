#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <string_view>

namespace ai {
using Features = std::array<float, 32>;
using Batch = std::array<Features, 16>;
using Scores = std::array<float, 16>;
struct Model {
    std::array<float, 32 * 16> hidden;
    std::array<float, 16> bias;
    std::array<float, 16> output;
    float offset;
};
static_assert(sizeof(Model) == 2180);
inline float predict(const Model& m, const Features& x, Scores& h) {
    float logit = m.offset;
    for (unsigned j = 0; j < 16; ++j) {
        float z = m.bias[j];
        for (unsigned i = 0; i < 32; ++i)
            z += m.hidden[i * 16 + j] * x[i];
        h[j] = std::max(0.f, z);
        logit += h[j] * m.output[j];
    }
    return 1.f / (1.f + std::exp(-logit));
}
Scores infer(const Model& model, const Batch& batch, unsigned count = 16);
bool using_cpu();
void release_npu();
} // namespace ai
