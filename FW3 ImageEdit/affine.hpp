#pragma once
#include <array>

namespace edit {
using Affine=std::array<float,6>;
inline constexpr Affine identityAffine{1,0,0,1,0,0};
}
