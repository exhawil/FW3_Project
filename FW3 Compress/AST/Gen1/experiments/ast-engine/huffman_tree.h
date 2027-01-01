#pragma once
#include <stdint.h>
#include <stddef.h>

// Shared with the generated copy of the pinned compressor.
typedef struct nodeElt_s {
    uint32_t count;
    uint16_t parent;
    uint8_t byte;
    uint8_t nbBits;
} nodeElt;

#ifdef __cplusplus
extern "C" {
void ast_sort_nodes(nodeElt*,const unsigned*,unsigned,void*);
unsigned ast_limit_tree(nodeElt*,unsigned,unsigned);
nodeElt* ast_tree_nodes(void*);
}
#endif
