#pragma once
#include <array>
#include <cmath>

namespace edit {
using Affine=std::array<float,6>;
inline constexpr Affine identityAffine{1,0,0,1,0,0};

// A rigid transform preserves the source pixel pitch. Filtering at subpixel
// positions would mix neighboring colors, even on quarter turns of odd-sized art.
inline bool preserves_pixel_size(const Affine& m) noexcept {
    constexpr float epsilon=1.e-5f;
    return std::abs(m[0]*m[0]+m[1]*m[1]-1.f)<epsilon &&
           std::abs(m[2]*m[2]+m[3]*m[3]-1.f)<epsilon &&
           std::abs(m[0]*m[2]+m[1]*m[3])<epsilon;
}
}
