cmake_minimum_required(VERSION 3.21)
project(FW3MediaPlay VERSION 0.9.35 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(FW3_UI_CORE "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core")

add_library(fw3_ui STATIC "${FW3_UI_CORE}/Fw3Ui.cpp" "${FW3_UI_CORE}/Fw3MediaToolbar.cpp" "${FW3_UI_CORE}/Fw3AudioPane.cpp" "${FW3_UI_CORE}/Fw3MediaInfo.cpp")
target_include_directories(fw3_ui PUBLIC "${FW3_UI_CORE}")
target_link_libraries(fw3_ui PUBLIC ole32 shell32 advapi32)
add_library(audio_output STATIC audio_output.cpp mpv_runtime.cpp audio_tools.cpp recording.cpp live_mix.cpp composition.cpp gpu_encode.cpp gpu_reader.cpp)
target_include_directories(audio_output PRIVATE "${FW3_UI_CORE}")
target_link_libraries(audio_output PUBLIC ole32 bcrypt windowscodecs d2d1 dwrite d3d11 dxgi mfplat mfuuid mfreadwrite)
add_executable(FW3MediaPlay WIN32 player.cpp mpv_engine.cpp motion.cpp video_quality.cpp
    seek_dialog.cpp seek_dialog.rc playlist_dialog.cpp playlist_dialog.rc
    playlist_file.cpp mediaplay.rc)
target_link_libraries(FW3MediaPlay PRIVATE audio_output fw3_ui comctl32 propsys d3d11 dxgi d3dcompiler delayimp)
target_compile_definitions(FW3MediaPlay PRIVATE FW3_MEDIA_GUI)

# One manifest for the build directory, MSI payload and size check.
set(quality_shaders FSR FW3Detail Anime4K_Clamp_Highlights Anime4K_Restore_CNN_Soft_M Anime4K_Upscale_CNN_x2_M CuNNy_fast_SOFT)
foreach(shader IN LISTS quality_shaders)
    configure_file("shaders/${shader}.glsl" "Shaders/${shader}.glsl" COPYONLY)
endforeach()
foreach(LEVEL IN ITEMS 1 2 3)
    if(LEVEL EQUAL 1)
        set(SIGMA 0.033)
        set(AMOUNT 0.42)
    elseif(LEVEL EQUAL 2)
        set(SIGMA 0.060)
        set(AMOUNT 0.72)
    else()
        set(SIGMA 0.095)
        set(AMOUNT 0.94)
    endif()
    list(APPEND quality_shaders FW3Clean${LEVEL})
    configure_file(shaders/FW3Clean.glsl.in "Shaders/FW3Clean${LEVEL}.glsl" @ONLY)
endforeach()
set(shader_files "")
foreach(shader IN LISTS quality_shaders)
    list(APPEND shader_files "${CMAKE_CURRENT_BINARY_DIR}/Shaders/${shader}.glsl")
endforeach()
add_custom_target(media_shaders
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/Shaders"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${shader_files} "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/Shaders"
    VERBATIM)
add_dependencies(FW3MediaPlay media_shaders)
target_link_options(FW3MediaPlay PRIVATE /DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll /DELAYLOAD:d3dcompiler_47.dll /DELAYLOAD:d3d11.dll /DELAYLOAD:dxgi.dll
    "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/player.manifest")
add_executable(fw3media cli.cpp motion.cpp platform.cpp mediaplay.rc)
target_link_libraries(fw3media PRIVATE d3d11 dxgi d3dcompiler audio_output mfplat mfuuid oleaut32 shlwapi mfreadwrite shell32 delayimp)
target_link_options(fw3media PRIVATE /DELAYLOAD:d3dcompiler_47.dll /DELAYLOAD:d3d11.dll /DELAYLOAD:dxgi.dll /DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll)

add_executable(FW3SeekProbe EXCLUDE_FROM_ALL tools/seek-probe.cpp tools/held-seek-probe.cpp)
target_link_libraries(FW3SeekProbe PRIVATE mmdevapi ole32 user32 gdi32 d3d11 dxgi)

foreach(target fw3_ui audio_output FW3MediaPlay fw3media)
    target_compile_definitions(${target} PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/WX;/permissive-;/Gy;/Gw>)
endforeach()
foreach(target FW3MediaPlay fw3media)
    target_link_options(${target} PRIVATE /OPT:REF /OPT:ICF /MANIFEST:EMBED)
endforeach()
target_link_options(FW3MediaPlay PRIVATE
    "/MANIFESTDEPENDENCY:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'")

find_program(FW3_WIX wix HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 Compress/build/wix-tools")
if(FW3_WIX)
    add_custom_target(FW3MediaPlayMsi
        COMMAND "${CMAKE_COMMAND}" "-DCONFIG=$<CONFIG>" "-DWIX=${FW3_WIX}"
            "-DGUI=$<TARGET_FILE:FW3MediaPlay>" "-DCLI=$<TARGET_FILE:fw3media>"
            "-DSHADERS=${quality_shaders}" "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}" "-DBUILD=${CMAKE_CURRENT_BINARY_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake"
        DEPENDS FW3MediaPlay fw3media VERBATIM)
endif()

