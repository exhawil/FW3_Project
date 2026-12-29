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
