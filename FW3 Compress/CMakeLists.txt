cmake_minimum_required(VERSION 3.22)
project(FW3Compress VERSION 1.1.77 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(INSTALL_PROJECT OFF CACHE BOOL "" FORCE)
set(LIBDEFLATE_BUILD_GZIP OFF CACHE BOOL "" FORCE)
set(LIBDEFLATE_BUILD_SHARED_LIB OFF CACHE BOOL "" FORCE)
set(LIBDEFLATE_ZLIB_SUPPORT OFF CACHE BOOL "" FORCE)
set(LIBDEFLATE_GZIP_SUPPORT OFF CACHE BOOL "" FORCE)
add_subdirectory(vendor/miniz)
add_subdirectory(vendor/libdeflate)
# ZIP uses the CRC32 implementation independently of the gzip container.
target_sources(libdeflate_static PRIVATE vendor/libdeflate/lib/crc32.c)
target_compile_definitions(miniz PRIVATE USE_EXTERNAL_MZCRC)
target_sources(miniz PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/miniz_crc.c")
target_link_libraries(miniz PRIVATE libdeflate_static)
set(FW3_UI_CORE "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core")
add_library(fw3_ui STATIC "${FW3_UI_CORE}/Fw3Ui.cpp" "${FW3_UI_CORE}/Fw3Save.cpp" "${FW3_UI_CORE}/Fw3Capture.cpp")
target_include_directories(fw3_ui PUBLIC "${FW3_UI_CORE}")
target_compile_definitions(fw3_ui PRIVATE UNICODE _UNICODE)
target_compile_options(fw3_ui PRIVATE /utf-8 /Gy /Gw)
option(BUILD_TESTING "Build component tests" OFF)
add_subdirectory(experiments/ast-engine EXCLUDE_FROM_ALL)
add_subdirectory(experiments/ast EXCLUDE_FROM_ALL)
add_subdirectory(experiments/ast-scheduling EXCLUDE_FROM_ALL)
add_executable(fw3 src/main.cpp src/ast/archive.cpp src/conflict.rc)
include(src/ast/duo.cmake)
target_link_libraries(fw3 PRIVATE fw3_ast ast_engine ast_io)
target_link_libraries(fw3 PRIVATE miniz libdeflate_static fw3_ui advapi32)
target_compile_options(fw3 PRIVATE /utf-8 /O2)
add_custom_command(TARGET fw3 POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
 "${CMAKE_CURRENT_SOURCE_DIR}/7z.dll" "$<TARGET_FILE_DIR:fw3>")
add_executable(FW3Compress WIN32 src/gui.cpp src/viewer.cpp src/app.rc)
target_link_options(FW3Compress PRIVATE /MANIFEST:EMBED "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core/controls.manifest")
target_compile_options(FW3Compress PRIVATE /utf-8)
target_link_libraries(FW3Compress PRIVATE fw3_ui shell32 ole32 advapi32)
foreach(target IN ITEMS fw3 FW3Compress)
    target_link_options(${target} PRIVATE /MANIFEST:EMBED
        "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/src/long-paths.manifest")
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/long-paths.manifest")
endforeach()
add_library(FW3Shell SHARED src/shell.cpp src/shell.def)
target_compile_options(FW3Shell PRIVATE /utf-8 /O2)
target_link_libraries(FW3Shell PRIVATE shell32 shlwapi ole32 advapi32)
add_executable(FW3Maintenance WIN32 src/maintenance.cpp)
target_compile_options(FW3Maintenance PRIVATE /utf-8 /O2)
target_link_libraries(FW3Maintenance PRIVATE shell32 shlwapi ole32 advapi32 crypt32 wintrust rstrtmgr windowsapp)
# Resource IDs follow the installed filenames in setup.cpp. Embed build outputs
# directly, including when packaging a configuration other than Release.
set(setup_payload
    "$<TARGET_FILE:fw3>"
    "$<TARGET_FILE:FW3Compress>"
    "${CMAKE_CURRENT_SOURCE_DIR}/FW3ContextMenu.msix"
    "${CMAKE_CURRENT_SOURCE_DIR}/FW3-local-dev.cer"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/zip.ico"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/7z.ico"
    "$<TARGET_FILE:FW3Shell>"
    "${CMAKE_CURRENT_SOURCE_DIR}/7z.dll"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/7zip/LICENSE.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/rar.ico"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/AST-LICENSE.txt"
    "${duo_binary}")
set(resource_text "#pragma code_page(65001)\n#include <windows.h>\n")
set(resource_id 0)
foreach(payload_file IN LISTS setup_payload)
    math(EXPR resource_id "${resource_id}+1")
    string(APPEND resource_text "${resource_id} RCDATA \"${payload_file}\"\n")
endforeach()
set(setup_resource "${CMAKE_CURRENT_BINARY_DIR}/installer/$<CONFIG>/setup.rc")
file(GENERATE OUTPUT "${setup_resource}.in" CONTENT "${resource_text}")
add_custom_command(OUTPUT "${setup_resource}"
    COMMAND "${CMAKE_COMMAND}" -E copy "${setup_resource}.in" "${setup_resource}"
    DEPENDS "${setup_resource}.in" ${setup_payload}
    VERBATIM)
add_custom_target(setup_resources DEPENDS "${setup_resource}")
add_dependencies(setup_resources fw3 FW3Compress FW3Shell)
add_executable(FW3Setup WIN32 EXCLUDE_FROM_ALL src/setup.cpp "${setup_resource}")
add_dependencies(FW3Setup setup_resources)
target_compile_options(FW3Setup PRIVATE /utf-8 /O2)
target_link_options(FW3Setup PRIVATE "/MANIFESTUAC:level='requireAdministrator' uiAccess='false'")
target_link_libraries(FW3Setup PRIVATE shell32 shlwapi ole32 advapi32 crypt32 wintrust windowsapp)
add_executable(FW3SetupCheck EXCLUDE_FROM_ALL src/setup.cpp "${setup_resource}")
add_dependencies(FW3SetupCheck setup_resources)
target_compile_definitions(FW3SetupCheck PRIVATE FW3_SETUP_TEST)
target_compile_options(FW3SetupCheck PRIVATE /utf-8 /O2)
target_link_libraries(FW3SetupCheck PRIVATE shell32 shlwapi ole32 advapi32 crypt32 wintrust windowsapp)

add_custom_command(TARGET FW3Setup POST_BUILD COMMAND "${CMAKE_COMMAND}"
    "-DINSTALLER=$<TARGET_FILE:FW3Setup>" "-DRESOURCE_FILE=${setup_resource}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/setup/check-size.cmake" VERBATIM)

find_program(FW3_WIX_EXECUTABLE NAMES wix HINTS "${CMAKE_CURRENT_SOURCE_DIR}/build/wix-tools")
if(FW3_WIX_EXECUTABLE)
    set(msi_file "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/FW3Compress-Setup.msi")
    add_custom_command(OUTPUT "${msi_file}"
        COMMAND "${FW3_WIX_EXECUTABLE}" build -arch x64 -culture ko-KR
            -d "Payload=$<TARGET_FILE_DIR:FW3Compress>" installer.wxs -o "${msi_file}"
        DEPENDS installer.wxs fw3 FW3Compress FW3Shell FW3Maintenance "${duo_binary}"
            7z.dll FW3ContextMenu.msix FW3-local-dev.cer
            vendor/AST-LICENSE.txt vendor/7zip/LICENSE.txt assets/zip.ico assets/7z.ico assets/rar.ico
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        VERBATIM)
    add_custom_target(FW3CompressMsi
        COMMAND "${CMAKE_COMMAND}" -E "$<IF:$<CONFIG:Release>,copy_if_different,true>"
            "${msi_file}" "${CMAKE_CURRENT_SOURCE_DIR}/../FW3Compress-Setup.msi"
        DEPENDS "${msi_file}"
        VERBATIM)
endif()
