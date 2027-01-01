# Keep the private Zstd symbols out of the primary engine and ZIP executable.
find_program(AST_PWSH pwsh REQUIRED)
file(GLOB ndk_bins "$ENV{LOCALAPPDATA}/Android/Sdk/ndk/*/toolchains/llvm/prebuilt/windows-x86_64/bin")
find_path(AST_LLVM_DIR clang-cl.exe HINTS "$ENV{LLVM_ROOT}/bin" ${ndk_bins}
    "C:/Program Files/LLVM/bin" REQUIRED)
if(NOT EXISTS "${AST_LLVM_DIR}/ld.lld.exe")
    message(FATAL_ERROR "AST_LLVM_DIR requires clang-cl.exe and ld.lld.exe")
endif()
set(duo_binary "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/FW3Ast.dll")
set(lab "${CMAKE_CURRENT_SOURCE_DIR}/experiments/ast-research")
file(GLOB duo_inputs CONFIGURE_DEPENDS "${lab}/*.inc" "${lab}/*.h" "${lab}/*.hpp")
file(GLOB_RECURSE duo_vendor CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../../vendor/ast1989/lib/*")
include(FetchContent)
FetchContent_GetProperties(engine_xxhash)
add_custom_command(OUTPUT "${duo_binary}"
    COMMAND "${AST_PWSH}" -NoProfile -File "${CMAKE_CURRENT_LIST_DIR}/build-duo.ps1"
        -Out "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>" -Llvm "${AST_LLVM_DIR}"
        -Vcvars "${CMAKE_GENERATOR_INSTANCE}/VC/Auxiliary/Build/vcvars64.bat"
        -Xxh "${engine_xxhash_SOURCE_DIR}"
    DEPENDS src/ast/build-duo.ps1 src/ast/duo-api.cpp src/ast/codecs.h
        "${lab}/duo-build.ps1" "${lab}/decode-lab.ps1" "${lab}/cmd-native.cpp"
        "${lab}/dispatch.c" "${lab}/gate.cpp" "${lab}/paired.cpp"
        "${engine_xxhash_SOURCE_DIR}/xxhash.h" ${duo_inputs} ${duo_vendor}
    VERBATIM)
add_custom_target(fw3_duo DEPENDS "${duo_binary}")
add_dependencies(fw3_ast_gen2 fw3_duo)
target_compile_definitions(fw3_ast_gen2 PRIVATE FW3_AST_DUO)
