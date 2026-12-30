cmake_minimum_required(VERSION 3.20)
project(FW3ImageView LANGUAGES C CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(FW3_WEBP "${CMAKE_CURRENT_SOURCE_DIR}/vendor/libwebp")
foreach(component ANIM_UTILS CWEBP DWEBP GIF2WEBP IMG2WEBP VWEBP WEBPINFO LIBWEBPMUX WEBPMUX EXTRAS)
    set(WEBP_BUILD_${component} OFF)
endforeach()
set(BUILD_SHARED_LIBS OFF)
add_subdirectory("${FW3_WEBP}" EXCLUDE_FROM_ALL)

set(FW3_COMPRESS "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 Compress")
set(FW3_UI_CORE "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core")
add_library(fw3_ui STATIC "${FW3_UI_CORE}/Fw3Ui.cpp" "${FW3_UI_CORE}/Fw3Save.cpp" "${FW3_UI_CORE}/Fw3Capture.cpp"
    "${FW3_UI_CORE}/Fw3ColorPicker.cpp")
target_include_directories(fw3_ui PUBLIC "${FW3_UI_CORE}")
target_compile_definitions(fw3_ui PRIVATE UNICODE _UNICODE)
target_compile_options(fw3_ui PRIVATE /utf-8 /Gy /Gw)

get_filename_component(FW3_KITS "[HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows Kits\\Installed Roots;KitsRoot10]" ABSOLUTE)
file(GLOB FW3_SDK_BINS LIST_DIRECTORIES true "${FW3_KITS}/bin/*/x64")
list(SORT FW3_SDK_BINS COMPARE NATURAL ORDER DESCENDING)
find_program(FW3_FXC fxc HINTS "${FW3_KITS}/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64"
    ${FW3_SDK_BINS} "$ENV{WindowsSdkDir}/bin/$ENV{WindowsSDKVersion}/x64" REQUIRED)
set(FW3_FSR "${CMAKE_CURRENT_SOURCE_DIR}/vendor/fsr1")
set(FW3_SHADER_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
foreach(pass EASU RCAS)
    set(header "${FW3_SHADER_DIR}/fw3_${pass}.hpp")
    list(APPEND FW3_SHADERS "${header}")
    add_custom_command(OUTPUT "${header}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${FW3_SHADER_DIR}"
        COMMAND "${FW3_FXC}" /nologo /T cs_5_0 /O3 /Qstrip_reflect /Qstrip_debug
            /D "FW3_${pass}=1" /Vn "fw3${pass}" /Fh "${header}" "${FW3_FSR}/viewer_pass.hlsl"
        DEPENDS "${FW3_FSR}/viewer_pass.hlsl" "${FW3_FSR}/ffx_a.h" "${FW3_FSR}/ffx_fsr1.h"
        VERBATIM)
endforeach()
add_library(imageview_core STATIC main.cpp archive.cpp image.cpp image_save.cpp image_webp.cpp loader.cpp associations.cpp gpu_view.cpp fsr_view.cpp
    neural_view.cpp folder_view.cpp immich.cpp immich_ui.cpp ${FW3_SHADERS})
target_include_directories(imageview_core PRIVATE "${FW3_COMPRESS}/src")
target_include_directories(imageview_core PRIVATE "${FW3_SHADER_DIR}")
target_link_libraries(imageview_core PUBLIC fw3_ui windowscodecs ole32 shell32 shlwapi advapi32 msimg32 gdiplus delayimp windowsapp)
target_link_libraries(imageview_core PRIVATE webpdemux webp winhttp crypt32 runtimeobject)
add_executable(FW3ImageView WIN32 gui_entry.cpp imageview.rc)
target_link_options(FW3ImageView PRIVATE /MANIFEST:EMBED "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core/controls.manifest")
add_executable(fw3image cli.cpp imageview.rc)
foreach(target imageview_core FW3ImageView fw3image)
    target_compile_definitions(${target} PRIVATE UNICODE _UNICODE)
    target_compile_options(${target} PRIVATE /utf-8 /W4 /permissive- /Gy /Gw)
endforeach()
foreach(target FW3ImageView fw3image)
    target_link_options(${target} PRIVATE /OPT:REF /OPT:ICF /MANIFEST:EMBED /DELAYLOAD:gdiplus.dll /DELAYLOAD:winhttp.dll)
    target_link_libraries(${target} PRIVATE imageview_core)
endforeach()

add_executable(ImageViewGpuBench EXCLUDE_FROM_ALL tests/gpu.cpp)
target_compile_definitions(ImageViewGpuBench PRIVATE UNICODE _UNICODE)
target_compile_options(ImageViewGpuBench PRIVATE /utf-8 /W4 /permissive-)
target_link_libraries(ImageViewGpuBench PRIVATE imageview_core)

set(FW3_IMAGEVIEW_DIST "${CMAKE_CURRENT_BINARY_DIR}/dist/$<CONFIG>")
set(FW3_NEURAL "${CMAKE_CURRENT_SOURCE_DIR}/vendor/neural")
add_custom_target(FW3ImageViewDist ALL
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${FW3_IMAGEVIEW_DIST}"
    # Remove only artifacts staged by the previous ImageView build.
    COMMAND "${CMAKE_COMMAND}" -E rm -f "${FW3_IMAGEVIEW_DIST}/fw3.exe" "${FW3_IMAGEVIEW_DIST}/7z.dll"
        "${FW3_IMAGEVIEW_DIST}/7-Zip-LICENSE.txt" "${FW3_IMAGEVIEW_DIST}/libdeflate-LICENSE.txt"
        "${FW3_IMAGEVIEW_DIST}/miniz-LICENSE.txt"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:FW3ImageView>"
        "$<TARGET_FILE:fw3image>" "${FW3_IMAGEVIEW_DIST}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${FW3_FSR}/LICENSE.txt"
        "${FW3_IMAGEVIEW_DIST}/FSR-LICENSE.txt"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${FW3_WEBP}/COPYING"
        "${FW3_IMAGEVIEW_DIST}/libwebp-LICENSE.txt"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${FW3_WEBP}/PATENTS"
        "${FW3_IMAGEVIEW_DIST}/libwebp-PATENTS.txt"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${FW3_NEURAL}/ArtCNN-C4F16.onnx" "${FW3_NEURAL}/SPANV2-x4.onnx"
        "${FW3_NEURAL}/ArtCNN-LICENSE.txt" "${FW3_NEURAL}/SPANV2-LICENSE.txt" "${FW3_IMAGEVIEW_DIST}"
    DEPENDS FW3ImageView fw3image
    VERBATIM)
add_custom_command(TARGET FW3ImageViewDist POST_BUILD
    COMMAND "${CMAKE_COMMAND}" "-DFOLDER=${FW3_IMAGEVIEW_DIST}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/report-size.cmake"
    VERBATIM)
