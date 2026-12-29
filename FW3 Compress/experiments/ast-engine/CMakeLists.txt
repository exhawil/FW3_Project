cmake_minimum_required(VERSION 3.22)
project(FW3_AST_Engine LANGUAGES C CXX)
include(CTest)
include(FetchContent)

# Pin codec and SIMD checksum sources. Keep their build options local.
set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "")
set(ZSTD_BUILD_SHARED OFF CACHE BOOL "")
set(ZSTD_BUILD_TESTS OFF CACHE BOOL "")
set(ZSTD_MULTITHREAD_SUPPORT OFF CACHE BOOL "")
set(ZSTD_LEGACY_SUPPORT OFF CACHE BOOL "")
FetchContent_Declare(engine_zstd
    GIT_REPOSITORY https://github.com/facebook/zstd.git
    GIT_TAG f8745da6ff1ad1e7bab384bd1f9d742439278e99
    SOURCE_SUBDIR build/cmake)
FetchContent_Declare(engine_xxhash
    GIT_REPOSITORY https://github.com/Cyan4973/xxHash.git
    GIT_TAG e626a72bc2321cd320e953a0ccf1584cad60f363
    SOURCE_SUBDIR include_only)
FetchContent_Declare(engine_lz4
    GIT_REPOSITORY https://github.com/lz4/lz4.git
    GIT_TAG ebb370ca83af193212df4dcbadcc5d87bc0de2f0
    SOURCE_SUBDIR lib)
FetchContent_MakeAvailable(engine_zstd engine_xxhash engine_lz4)

# MSVC lacks the per-function BMI2 dispatch used by upstream on GCC/Clang.
# Specialize only the two hot translation units from the pinned dependency.
if(CMAKE_C_COMPILER_ID STREQUAL "MSVC" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64)$")
    set(dec "${engine_zstd_SOURCE_DIR}/lib/decompress")
    add_library(ast_avx_decode OBJECT "${dec}/zstd_decompress_block.c" "${dec}/huf_decompress.c")
    target_compile_options(ast_avx_decode PRIVATE /arch:AVX2)
    target_compile_definitions(ast_avx_decode PRIVATE ZSTD_DISABLE_ASM ZSTD_LEGACY_SUPPORT=0
        ZSTD_HEAPMODE=0 XXH_NAMESPACE=ZSTD_ _CRT_SECURE_NO_WARNINGS)
    foreach(sym ZSTD_decompressBlock ZSTD_getcBlockSize ZSTD_decodeSeqHeaders ZSTD_checkContinuity
            ZSTD_decompressBlock_internal ZSTD_buildFSETable ZSTD_decompressBlock_deprecated
            ZSTD_decodeLiteralsBlock_wrapper HUF_selectDecoder HUF_decompress1X_DCtx_wksp
            HUF_decompress1X2_DCtx_wksp HUF_decompress1X_usingDTable HUF_decompress1X1_DCtx_wksp
            HUF_decompress4X_usingDTable HUF_decompress4X_hufOnly_wksp HUF_readDTableX1_wksp HUF_readDTableX2_wksp)
        target_compile_definitions(ast_avx_decode PRIVATE "${sym}=ast_avx_${sym}")
    endforeach()
    set_property(SOURCE "${dec}/zstd_decompress.c" TARGET_DIRECTORY libzstd_static APPEND PROPERTY
        COMPILE_DEFINITIONS ZSTD_decompressBlock_internal=ast_dispatch_block)
    target_sources(libzstd_static PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/decode_dispatch.cpp" $<TARGET_OBJECTS:ast_avx_decode>)
    target_include_directories(libzstd_static PRIVATE "${dec}")
endif()

add_library(ast_engine STATIC engine.cpp match.cpp "${engine_lz4_SOURCE_DIR}/lib/lz4.c")
target_compile_features(ast_engine PUBLIC cxx_std_20)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64)$" AND NOT CMAKE_OSX_ARCHITECTURES
   AND (MSVC OR CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang"))
    target_sources(ast_engine PRIVATE avx2.cpp)
    target_compile_definitions(ast_engine PRIVATE FW3_XXH_AVX2)
    if(MSVC)
        set_source_files_properties(avx2.cpp PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
    else()
        set_source_files_properties(avx2.cpp PROPERTIES COMPILE_OPTIONS "-mavx2")
    endif()
endif()
target_include_directories(ast_engine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(ast_engine PRIVATE "${engine_zstd_SOURCE_DIR}/lib" "${engine_xxhash_SOURCE_DIR}" "${engine_lz4_SOURCE_DIR}/lib")
target_link_libraries(ast_engine PRIVATE libzstd_static)

if(BUILD_TESTING)
    add_executable(engine_test test.cpp)
    target_link_libraries(engine_test PRIVATE ast_engine)
    add_test(NAME engine_test COMMAND engine_test)
endif()

option(AST_ENGINE_BENCH "Build the standalone comparison tool" OFF)
if(AST_ENGINE_BENCH)
    add_subdirectory(../ast preprocess)
    add_subdirectory(../ast-pipeline pipeline)
endif()
