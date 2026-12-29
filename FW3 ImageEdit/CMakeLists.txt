cmake_minimum_required(VERSION 3.20)
project(FW3ImageEdit LANGUAGES CXX RC)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/utf-8> $<$<COMPILE_LANGUAGE:CXX>:/W4>
    $<$<COMPILE_LANGUAGE:CXX>:/permissive-> $<$<COMPILE_LANGUAGE:CXX>:/Gy> $<$<COMPILE_LANGUAGE:CXX>:/Gw>)
set(core "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core")
add_library(fw3_ui STATIC "${core}/Fw3Ui.cpp" "${core}/Fw3Save.cpp" "${core}/Fw3DocumentUi.cpp"
    "${core}/Fw3Dock.cpp" "${core}/Fw3ColorPicker.cpp" "${core}/Fw3Tabs.cpp")
target_include_directories(fw3_ui PUBLIC "${core}")
target_link_libraries(fw3_ui PUBLIC comctl32 ole32 shell32 shlwapi uxtheme dwmapi)
add_library(imageedit_core STATIC raster.cpp codec.cpp document.cpp project.cpp selection.cpp draw.cpp workflow.cpp)
target_link_libraries(imageedit_core PUBLIC fw3_ui windowscodecs cabinet d2d1 dwrite)
add_executable(FW3ImageEdit WIN32 window.cpp canvas.cpp clipboard.cpp output_dialogs.cpp imageedit.rc)
target_link_options(FW3ImageEdit PRIVATE /MANIFEST:EMBED "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core/controls.manifest")
target_link_libraries(FW3ImageEdit PRIVATE imageedit_core d2d1 imm32 delayimp)
target_link_options(FW3ImageEdit PRIVATE /DELAYLOAD:d2d1.dll)
add_executable(fw3imageedit-cli cli.cpp imageedit.rc)
add_executable(imageedit-canvas-test EXCLUDE_FROM_ALL tests/canvas-render.cpp canvas.cpp)
set_target_properties(imageedit-canvas-test PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/tests")
target_compile_definitions(imageedit-canvas-test PRIVATE FW3_CANVAS_TEST)
target_link_libraries(imageedit-canvas-test PRIVATE imageedit_core)
add_executable(imageedit-resample-test EXCLUDE_FROM_ALL tests/resample.cpp)
set_target_properties(imageedit-resample-test PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/tests")
target_link_libraries(imageedit-resample-test PRIVATE imageedit_core)
add_executable(imageedit-png-test EXCLUDE_FROM_ALL tests/png-encode.cpp)
set_target_properties(imageedit-png-test PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/tests")
target_link_libraries(imageedit-png-test PRIVATE imageedit_core)
set_target_properties(fw3imageedit-cli PROPERTIES OUTPUT_NAME fw3imgedit)
target_link_libraries(fw3imageedit-cli PRIVATE imageedit_core)
target_link_libraries(fw3imageedit-cli PRIVATE delayimp)
target_link_options(fw3imageedit-cli PRIVATE /DELAYLOAD:d2d1.dll /DELAYLOAD:dwrite.dll)
target_link_options(FW3ImageEdit PRIVATE /DELAYLOAD:dwrite.dll)
target_link_options(FW3ImageEdit PRIVATE /DELAYLOAD:imm32.dll)
foreach(target FW3ImageEdit fw3imageedit-cli)
    target_link_options(${target} PRIVATE /OPT:REF /OPT:ICF /MANIFEST:EMBED
        "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/imageedit.manifest")
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/imageedit.manifest")
endforeach()

find_program(FW3_WIX NAMES wix HINTS
    "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 Compress/build/wix-tools")
add_custom_target(ImageEditRelease
    COMMAND "${CMAKE_COMMAND}" "-DCONFIG=$<CONFIG>" "-DWIX=${FW3_WIX}"
        "-DBIN=$<TARGET_FILE_DIR:FW3ImageEdit>" "-DSTAGING=${CMAKE_CURRENT_BINARY_DIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake"
    DEPENDS FW3ImageEdit fw3imageedit-cli
    VERBATIM)
