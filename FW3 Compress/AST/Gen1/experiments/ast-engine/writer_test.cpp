#include "writer_checks.hpp"
extern "C" {
decltype(ZSTD_encodeSequences) ast_dispatch_sequences;
}

int main() {
    return checkWriter([](auto... args) {
        return ast_dispatch_sequences(args...,0,0);
    }) ? 0 : 1;
}
