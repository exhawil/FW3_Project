cmake_minimum_required(VERSION 3.21)
project(FW3MediaPlay VERSION 0.4.112 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(FW3_UI_CORE "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core")

add_library(fw3_ui STATIC "${FW3_UI_CORE}/Fw3Ui.cpp" "${FW3_UI_CORE}/Fw3MediaToolbar.cpp")
target_include_directories(fw3_ui PUBLIC "${FW3_UI_CORE}")
target_link_libraries(fw3_ui PUBLIC ole32 shell32 advapi32)
set(FW3_FFMPEG "${CMAKE_CURRENT_SOURCE_DIR}/build/deps/ffmpeg" CACHE PATH "Minimal FFmpeg installation")
set(FW3_SUBTITLES "${CMAKE_CURRENT_SOURCE_DIR}/build/deps/subtitle" CACHE PATH "Minimal ASS renderer installation")
add_library(playback STATIC playback.cpp platform.cpp audio_output.cpp)
target_link_libraries(playback PUBLIC mfplat mfuuid ole32 oleaut32 shlwapi dcomp)
add_executable(FW3MediaPlay WIN32 player.cpp surround.cpp subtitles.cpp subtitle_text.cpp embedded_subtitles.cpp
    seek_preview.cpp preview_surface.cpp seek_dialog.cpp seek_dialog.rc playlist_dialog.cpp playlist_dialog.rc
    playback_statistics.rc frame_capture.cpp playlist_file.cpp mediaplay.rc)
target_link_libraries(FW3MediaPlay PRIVATE playback fw3_ui comctl32 mfreadwrite d3d11 dwmapi windowscodecs runtimeobject)
target_include_directories(FW3MediaPlay SYSTEM PRIVATE "${FW3_FFMPEG}/include" "${FW3_SUBTITLES}/include")
target_link_libraries(FW3MediaPlay PRIVATE delayimp
    "${FW3_FFMPEG}/bin/avcodec.lib" "${FW3_FFMPEG}/bin/avutil.lib" "${FW3_FFMPEG}/bin/avformat.lib"
    "${FW3_FFMPEG}/bin/swresample.lib"
    "${FW3_SUBTITLES}/lib/libass-9.lib")
target_link_options(FW3MediaPlay PRIVATE /DELAYLOAD:avcodec-62.dll /DELAYLOAD:avutil-60.dll /DELAYLOAD:avformat-62.dll /DELAYLOAD:swresample-6.dll
    /DELAYLOAD:libass-9.dll /DELAYLOAD:dwmapi.dll "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/player.manifest")
foreach(dll avcodec-62.dll avutil-60.dll avformat-62.dll swresample-6.dll)
    add_custom_command(TARGET FW3MediaPlay POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${FW3_FFMPEG}/bin/${dll}" "$<TARGET_FILE_DIR:FW3MediaPlay>")
endforeach()
foreach(dll libass-9.dll fribidi-0.dll)
    add_custom_command(TARGET FW3MediaPlay POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${FW3_SUBTITLES}/bin/${dll}" "$<TARGET_FILE_DIR:FW3MediaPlay>")
endforeach()
add_executable(fw3media cli.cpp mediaplay.rc)
target_link_libraries(fw3media PRIVATE playback mfreadwrite shell32 delayimp)
target_link_options(fw3media PRIVATE /DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll)

add_executable(FW3SeekProbe EXCLUDE_FROM_ALL tools/seek-probe.cpp tools/held-seek-probe.cpp)
target_link_libraries(FW3SeekProbe PRIVATE mmdevapi ole32 user32 gdi32 d3d11 dxgi)

add_executable(FW3FrameProbe EXCLUDE_FROM_ALL tools/frame-probe.cpp preview_surface.cpp)
target_link_libraries(FW3FrameProbe PRIVATE playback mfreadwrite d3d11 dxgi user32 gdi32)

foreach(target fw3_ui playback FW3MediaPlay fw3media)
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
            "-DRUNTIME=$<TARGET_FILE_DIR:FW3MediaPlay>"
            "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}" "-DBUILD=${CMAKE_CURRENT_BINARY_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake"
        DEPENDS FW3MediaPlay fw3media VERBATIM)
endif()

