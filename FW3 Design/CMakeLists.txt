cmake_minimum_required(VERSION 3.20)
project(FW3Design VERSION 0.2.125 LANGUAGES CXX RC)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/utf-8> $<$<COMPILE_LANGUAGE:CXX>:/W4>
    $<$<COMPILE_LANGUAGE:CXX>:/permissive-> $<$<COMPILE_LANGUAGE:CXX>:/Gy> $<$<COMPILE_LANGUAGE:CXX>:/Gw>)

set(core "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core")
add_library(fw3_ui STATIC "${core}/Fw3Ui.cpp" "${core}/Fw3Save.cpp" "${core}/Fw3ColorPicker.cpp" "${core}/Fw3Tabs.cpp")
target_include_directories(fw3_ui PUBLIC "${core}")
target_link_libraries(fw3_ui PUBLIC comctl32 ole32 shell32 shlwapi uxtheme dwmapi uuid)

add_library(design_model STATIC design.cpp tools.cpp connectors.cpp components.cpp console_edit.cpp history.cpp icons.cpp merge.cpp shape_image.cpp library.cpp vector_api.cpp vector_text.cpp)
target_include_directories(design_model PUBLIC "${core}")
target_link_libraries(design_model PUBLIC windowsapp ole32 d2d1 delayimp windowscodecs crypt32 winhttp shell32 gdiplus)
target_link_options(design_model INTERFACE /DELAYLOAD:d2d1.dll /DELAYLOAD:winhttp.dll)

add_library(design_canvas STATIC canvas.cpp neon.cpp preview.cpp pdf_page.cpp)
target_link_libraries(design_canvas PUBLIC design_model fw3_ui gdiplus)

add_executable(FW3DesignMeasure EXCLUDE_FROM_ALL tests/measure-vectors.cpp)
target_link_libraries(FW3DesignMeasure PRIVATE design_canvas)
add_executable(FW3DesignInput EXCLUDE_FROM_ALL tests/measure-input.cpp)
target_link_libraries(FW3DesignInput PRIVATE design_model fw3_ui)

add_executable(FW3DesignApp WIN32 window.cpp canvas_navigation.cpp icon_picker.cpp layer_picker.cpp
    design_clipboard.cpp shortcuts.cpp node_editor.cpp design.rc)
target_link_options(FW3DesignApp PRIVATE /MANIFEST:EMBED "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core/controls.manifest")
set_target_properties(FW3DesignApp PROPERTIES OUTPUT_NAME FW3Design)
target_link_libraries(FW3DesignApp PRIVATE design_canvas imm32 comdlg32)
target_link_options(FW3DesignApp PRIVATE /DELAYLOAD:imm32.dll)
add_executable(FW3DesignCli cli.cpp design.rc)
set_target_properties(FW3DesignCli PROPERTIES OUTPUT_NAME fw3design-cli)
target_link_libraries(FW3DesignCli PRIVATE design_canvas winspool)
target_link_options(FW3DesignCli PRIVATE /DELAYLOAD:winspool.drv)
target_link_options(FW3DesignCli PRIVATE /DELAYLOAD:gdiplus.dll)

foreach(target FW3DesignApp FW3DesignCli)
    target_compile_definitions(${target} PRIVATE
        "FW3_DESIGN_VERSION_NUM=${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0"
        "FW3_DESIGN_VERSION_TEXT=\"${PROJECT_VERSION}\"")
    target_link_options(${target} PRIVATE /OPT:REF /OPT:ICF /MANIFEST:EMBED
        "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/design.manifest")
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/design.manifest")
endforeach()

find_program(FW3_WIX NAMES wix HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 Compress/build/wix-tools")
add_custom_target(DesignRelease
    COMMAND "${CMAKE_COMMAND}" "-DCONFIG=$<CONFIG>" "-DWIX=${FW3_WIX}"
        "-DBIN=$<TARGET_FILE_DIR:FW3DesignApp>" "-DSTAGING=${CMAKE_CURRENT_BINARY_DIR}" "-DVERSION=${PROJECT_VERSION}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake"
    DEPENDS FW3DesignApp FW3DesignCli VERBATIM)
