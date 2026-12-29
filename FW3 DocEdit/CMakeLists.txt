cmake_minimum_required(VERSION 3.21)
project(FW3DocEdit VERSION 2.2.32 LANGUAGES C CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/utf-8> $<$<COMPILE_LANGUAGE:CXX>:/Gy> $<$<COMPILE_LANGUAGE:CXX>:/Gw>)

set(core "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core")
add_library(fw3_ui STATIC "${core}/Fw3Ui.cpp" "${core}/Fw3DocumentUi.cpp" "${core}/Fw3Save.cpp" "${core}/Fw3Tabs.cpp"
    "${core}/Fw3AddressBook.cpp" "${core}/Fw3MailContacts.cpp" "${core}/Fw3ColorPicker.cpp")
target_include_directories(fw3_ui PUBLIC "${core}")
target_link_libraries(fw3_ui PUBLIC comctl32 ole32 oleaut32 shell32 shlwapi advapi32 uxtheme dwmapi windowscodecs winsqlite3)

set(textview "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 TextView")
set(scintilla "${textview}/vendor/scintilla")
include("${textview}/lexilla.cmake")
file(GLOB editor_sources CONFIGURE_DEPENDS "${scintilla}/src/*.cxx" "${scintilla}/win32/*.cxx")
list(FILTER editor_sources EXCLUDE REGEX "/ScintillaDLL\\.cxx$")
add_library(scintilla STATIC ${editor_sources})
set_source_files_properties("${scintilla}/win32/SurfaceD2D.cxx" "${scintilla}/win32/ScintillaWin.cxx" "${scintilla}/src/PositionCache.cxx" "${scintilla}/src/Editor.cxx" PROPERTIES COMPILE_DEFINITIONS FW3_LIGHTWEIGHT_DC)
target_include_directories(scintilla SYSTEM PUBLIC "${scintilla}/include")
target_include_directories(scintilla PRIVATE "${scintilla}/src" "${scintilla}/win32")
target_link_libraries(scintilla PUBLIC imm32 ole32 oleaut32)

set(miniz "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 Compress/vendor/miniz")
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/miniz_export.h" CONTENT "#define MINIZ_EXPORT\n")
add_library(book_zip STATIC "${miniz}/miniz.c" "${miniz}/miniz_tinfl.c" "${miniz}/miniz_zip.c")
target_compile_definitions(book_zip PUBLIC MINIZ_NO_ARCHIVE_WRITING_APIS MINIZ_NO_DEFLATE_APIS MINIZ_NO_ZLIB_APIS)
target_include_directories(book_zip SYSTEM PUBLIC "${miniz}" "${CMAKE_CURRENT_BINARY_DIR}")
set(md4c "${textview}/vendor/md4c")
add_library(markdown STATIC "${md4c}/md4c.c" "${md4c}/entity.c")
target_compile_definitions(markdown PUBLIC MD4C_USE_UTF16)
target_include_directories(markdown SYSTEM PUBLIC "${md4c}")
set(reader_sources document.cpp find.cpp json.cpp markdown.cpp pdf.cpp recent.cpp subtitles.cpp syntax.cpp
    syntax_profile.cpp epub.cpp pdf_runtime.cpp)
list(TRANSFORM reader_sources PREPEND "${textview}/")
add_library(textview_core STATIC ${reader_sources})
target_include_directories(textview_core PUBLIC "${core}" "${textview}/vendor/pdfium")
target_link_libraries(textview_core PRIVATE markdown book_zip xmllite shlwapi bcrypt winhttp)
set(viewer_sources viewer.cpp markdown_clipboard.cpp canvas.cpp canvas_wrap.cpp canvas_selection.cpp source_view.cpp pdf_view.cpp
    pdf_ocr.cpp file_state.cpp file_watch.cpp source_syntax.cpp wheel_scroll.cpp)
list(TRANSFORM viewer_sources PREPEND "${textview}/")
add_library(docedit_core STATIC document.cpp textview.cpp editing.cpp)
target_include_directories(docedit_core PRIVATE "${textview}")
target_link_libraries(docedit_core PUBLIC fw3_ui PRIVATE textview_core)
set(document_ui_sources chooser.cpp extensions.cpp history.cpp session.cpp mail_document.cpp
    ${viewer_sources} "${core}/Fw3PasswordDialog.rc")
add_executable(FW3DocEdit WIN32 window.cpp docedit.rc ${document_ui_sources})
target_link_options(FW3DocEdit PRIVATE /MANIFEST:EMBED "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core/controls.manifest")
target_compile_definitions(FW3DocEdit PRIVATE FW3_DOCUMENT_GUI)
target_include_directories(FW3DocEdit PRIVATE "${textview}")
set_target_properties(FW3DocEdit PROPERTIES OUTPUT_NAME FW3DocumentEdit)
target_link_libraries(FW3DocEdit PRIVATE docedit_core textview_core scintilla lexilla bcrypt)
# The two public command names share one copy of the parsers and codecs.
add_library(FW3DocumentCommands SHARED cli.cpp docedit.rc)
target_compile_definitions(FW3DocumentCommands PRIVATE FW3_COMMAND_DLL)
target_include_directories(FW3DocumentCommands PRIVATE "${textview}")
target_link_libraries(FW3DocumentCommands PRIVATE docedit_core document_cli)
add_library(document_cli STATIC "${textview}/cli.cpp")
target_link_libraries(document_cli PUBLIC textview_core)
add_executable(fw3text cli_main.cpp docedit.rc)
target_compile_definitions(fw3text PRIVATE FW3_TEXT_COMMANDS)
add_executable(fw3docedit-cli cli_main.cpp docedit.rc)
set_target_properties(fw3docedit-cli PROPERTIES OUTPUT_NAME fw3docedit)
foreach(target fw3text fw3docedit-cli)
    target_link_libraries(${target} PRIVATE FW3DocumentCommands shell32)
    target_compile_definitions(${target} PRIVATE $<$<CONFIG:Release>:FW3_COMMAND_ENTRY>)
    target_link_options(${target} PRIVATE $<$<CONFIG:Release>:/ENTRY:document_command_entry>)
endforeach()
target_link_options(FW3DocumentCommands PRIVATE /OPT:REF /OPT:ICF)

foreach(target fw3text document_cli FW3DocumentCommands textview_core fw3_ui docedit_core FW3DocEdit fw3docedit-cli)
    target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4;/permissive->)
endforeach()
foreach(target fw3text FW3DocEdit fw3docedit-cli)
    target_link_options(${target} PRIVATE /OPT:REF /OPT:ICF /MANIFEST:EMBED
        "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/docedit.manifest")
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/docedit.manifest")
endforeach()

add_executable(FW3DocEditTests EXCLUDE_FROM_ALL tests/editing_tests.cpp)
target_link_libraries(FW3DocEditTests PRIVATE docedit_core scintilla)

# Runs only on explicit request. Never shipped with the editor.
add_executable(FW3DocEditBench EXCLUDE_FROM_ALL tests/interaction.cpp ${document_ui_sources})
target_compile_definitions(FW3DocEditBench PRIVATE FW3_INTERACTION_TEST)
target_include_directories(FW3DocEditBench PRIVATE "${textview}")
target_link_libraries(FW3DocEditBench PRIVATE docedit_core textview_core scintilla lexilla bcrypt oleacc)
# Keep file and line information for callback failures in the optimized test
# window. The application and MSI never receive this test target or its PDB.
target_compile_options(FW3DocEditBench PRIVATE $<$<AND:$<CONFIG:Release>,$<COMPILE_LANGUAGE:CXX>>:/Z7>)
target_link_options(FW3DocEditBench PRIVATE $<$<CONFIG:Release>:/DEBUG:FULL> /OPT:REF /OPT:ICF /MANIFEST:EMBED
    "/MANIFESTINPUT:${core}/controls.manifest" "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/docedit.manifest")

find_program(FW3_WIX wix HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 Compress/build/wix-tools")
add_custom_target(FW3DocEditMsi
    COMMAND "${CMAKE_COMMAND}" "-DCONFIG=$<CONFIG>" "-DWIX=${FW3_WIX}"
        "-DBIN=$<TARGET_FILE_DIR:FW3DocEdit>" "-DSTAGING=${CMAKE_CURRENT_BINARY_DIR}"
        "-DLICENSE=${textview}/vendor/lexilla/License.txt"
        "-DPROFILE_LICENSE=${textview}/vendor/scite/License.txt" -P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake"
    DEPENDS FW3DocEdit fw3docedit-cli fw3text VERBATIM)
