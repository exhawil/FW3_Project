include(FetchContent)
FetchContent_Declare(engine_xxhash
    GIT_REPOSITORY https://github.com/Cyan4973/xxHash.git
    GIT_TAG e626a72bc2321cd320e953a0ccf1584cad60f363
    SOURCE_SUBDIR include_only)
FetchContent_MakeAvailable(engine_xxhash)

add_library(fw3_ast_gen3 STATIC archive.cpp stream.cpp io/file.cpp io/tree.cpp io/placement.cpp)
target_include_directories(fw3_ast_gen3 PUBLIC . io PRIVATE "${engine_xxhash_SOURCE_DIR}" ../../src)
target_compile_features(fw3_ast_gen3 PUBLIC cxx_std_20)
target_compile_options(fw3_ast_gen3 PRIVATE /utf-8)
set_source_files_properties(archive.cpp stream.cpp PROPERTIES COMPILE_DEFINITIONS NOMINMAX)
set_source_files_properties(stream.cpp PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
target_link_libraries(fw3_ast_gen3 PRIVATE ntdll libdeflate_static)
include(src/ast/duo.cmake)
