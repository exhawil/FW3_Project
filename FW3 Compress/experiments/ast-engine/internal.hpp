#pragma once
#include "engine.hpp"
#include <array>

namespace fw3::ast::engine {
namespace detail {
using Table = std::array<std::uint32_t,1u<<15>;
std::size_t pack(Input, Output, Table&) noexcept;
bool unpack(Input, Output) noexcept;
}
}
