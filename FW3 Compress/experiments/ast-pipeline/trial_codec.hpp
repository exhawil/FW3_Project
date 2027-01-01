#pragma once
#include "../../AST/Gen2/src/ast/codec.hpp"
static fs::path path(std::size_t i) {
    return fs::path("corpus")/std::to_string(i%32)/std::to_string(i);
}
