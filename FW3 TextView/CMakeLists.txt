cmake_minimum_required(VERSION 3.21)
project(FW3TextView VERSION 1.7.5 LANGUAGES C CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(FW3_UI_CORE "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core")
set(PDFIUM "${CMAKE_CURRENT_SOURCE_DIR}/vendor/pdfium")
set(MD4C "${CMAKE_CURRENT_SOURCE_DIR}/vendor/md4c")
add_library(md4c STATIC "${MD4C}/md4c.c" "${MD4C}/entity.c")
target_include_directories(md4c SYSTEM PUBLIC "${MD4C}")
target_compile_definitions(md4c PUBLIC MD4C_USE_UTF16 NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(md4c PRIVATE /utf-8 /Gy /Gw)

set(SCINTILLA "${CMAKE_CURRENT_SOURCE_DIR}/vendor/scintilla")
include(lexilla.cmake)

file(GLOB editor_sources CONFIGURE_DEPENDS "${SCINTILLA}/src/*.cxx" "${SCINTILLA}/win32/*.cxx")
list(FILTER editor_sources EXCLUDE REGEX "/ScintillaDLL\\.cxx$")
add_library(scintilla STATIC ${editor_sources})
target_include_directories(scintilla SYSTEM PUBLIC "${SCINTILLA}/include")
target_include_directories(scintilla PRIVATE "${SCINTILLA}/src" "${SCINTILLA}/win32")
target_compile_definitions(scintilla PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(scintilla PRIVATE /utf-8 /Gy /Gw)
target_link_libraries(scintilla PUBLIC imm32 ole32 oleaut32)

add_library(fw3_ui STATIC "${FW3_UI_CORE}/Fw3Ui.cpp" "${FW3_UI_CORE}/Fw3DocumentUi.cpp")
target_include_directories(fw3_ui PUBLIC "${FW3_UI_CORE}")
target_link_libraries(fw3_ui PUBLIC ole32 shell32 advapi32)

add_library(textview_core STATIC document.cpp find.cpp json.cpp markdown.cpp pdf.cpp recent.cpp subtitles.cpp syntax.cpp syntax_profile.cpp)
target_include_directories(textview_core PUBLIC "${FW3_UI_CORE}")
target_include_directories(textview_core SYSTEM PRIVATE "${PDFIUM}")
target_link_libraries(textview_core PRIVATE md4c)
add_executable(FW3TextView WIN32 viewer.cpp source_syntax.cpp canvas.cpp canvas_wrap.cpp canvas_selection.cpp
    source_view.cpp pdf_view.cpp pdf_ocr.cpp file_state.cpp file_watch.cpp textview.rc
    "${FW3_UI_CORE}/Fw3PasswordDialog.rc")
target_link_libraries(FW3TextView PRIVATE textview_core fw3_ui scintilla lexilla uxtheme)
add_executable(fw3text cli.cpp textview.rc)
target_link_libraries(fw3text PRIVATE textview_core shell32)
foreach(target fw3_ui textview_core FW3TextView fw3text)
    target_compile_definitions(${target} PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/permissive-;/Gy;/Gw>)
endforeach()
foreach(target FW3TextView fw3text)
    target_link_options(${target} PRIVATE /OPT:REF /OPT:ICF /MANIFEST:EMBED)
endforeach()
set(viewer_runtime_dir "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>")
set_target_properties(FW3TextView fw3text PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${viewer_runtime_dir}")
add_custom_target(fw3_pdfium_runtime
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${viewer_runtime_dir}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PDFIUM}/pdfium.dll" "${viewer_runtime_dir}/pdfium.dll"
    VERBATIM)
add_dependencies(FW3TextView fw3_pdfium_runtime)
add_dependencies(fw3text fw3_pdfium_runtime)

target_link_options(FW3TextView PRIVATE
    "/MANIFESTDEPENDENCY:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'")

find_program(FW3_WIX wix HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 Compress/build/wix-tools")
if(FW3_WIX)
    add_custom_target(FW3TextViewMsi
        COMMAND "${CMAKE_COMMAND}" "-DCONFIG=$<CONFIG>" "-DWIX=${FW3_WIX}"
            "-DGUI=$<TARGET_FILE:FW3TextView>" "-DCLI=$<TARGET_FILE:fw3text>"
            "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}" "-DBUILD=${CMAKE_CURRENT_BINARY_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake"
        DEPENDS FW3TextView fw3text
        VERBATIM)
endif()
