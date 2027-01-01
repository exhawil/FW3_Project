# Keep the public builder intact for differential tests and ambiguous ties.
# Only the pinned compressor's final table build uses the AST implementation.
mark("typedef struct nodeElt_s {
    U32 count;
    U16 parent;
    BYTE byte;
    BYTE nbBits;
} nodeElt;" "#include \"${CMAKE_CURRENT_SOURCE_DIR}/huffman_tree.h\"")
# Expose the two private helpers and the workspace layout to the C++ builder.
mark("size_t HUF_estimateCompressedSize("
"void ast_sort_nodes(nodeElt* nodes, const unsigned* freq, U32 maxSymbol, void* scratch) {
    HUF_sort(nodes, freq, maxSymbol, ((HUF_buildCTable_wksp_tables*)scratch)->rankPosition);
}
U32 ast_limit_tree(nodeElt* nodes, U32 last, U32 limit) {
    return HUF_setMaxHeight(nodes, last, limit);
}
nodeElt* ast_tree_nodes(void* scratch) {
    return ((HUF_buildCTable_wksp_tables*)scratch)->huffNodeTbl + 1;
}
extern size_t ast_build_table(HUF_CElt*, const unsigned*, U32, U32, void*, size_t);

size_t HUF_estimateCompressedSize(")
# Small literal batches spend a larger share of their time building tables.
mark("size_t const maxBits = HUF_buildCTable_wksp(table->CTable, table->count,"
     "size_t const maxBits = (srcSize <= 16384 ? ast_build_table : HUF_buildCTable_wksp)(table->CTable, table->count,")
