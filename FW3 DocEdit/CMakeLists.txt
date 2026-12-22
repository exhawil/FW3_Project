cmake_minimum_required(VERSION 3.21)
project(FW3DocEdit VERSION 2.1.30 LANGUAGES C CXX RC)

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
target_include_directories(scintilla SYSTEM PUBLIC "${scintilla}/include")
target_include_directories(scintilla PRIVATE "${scintilla}/src" "${scintilla}/win32")
target_link_libraries(scintilla PUBLIC imm32 ole32 oleaut32)

set(miniz "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 Compress/vendor/miniz")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/miniz_export.h" "#define MINIZ_EXPORT\n")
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
add_executable(fw3text "${textview}/cli.cpp" docedit.rc)
target_link_libraries(fw3text PRIVATE textview_core shell32)
set(viewer_sources viewer.cpp markdown_clipboard.cpp canvas.cpp canvas_wrap.cpp canvas_selection.cpp source_view.cpp pdf_view.cpp
    pdf_ocr.cpp file_state.cpp file_watch.cpp source_syntax.cpp wheel_scroll.cpp)
list(TRANSFORM viewer_sources PREPEND "${textview}/")
add_library(docedit_core STATIC document.cpp textview.cpp)
target_link_libraries(docedit_core PUBLIC fw3_ui)
add_executable(FW3DocEdit WIN32 window.cpp extensions.cpp history.cpp session.cpp mail_document.cpp docedit.rc
    ${viewer_sources} "${core}/Fw3PasswordDialog.rc")
target_link_options(FW3DocEdit PRIVATE /MANIFEST:EMBED "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core/controls.manifest")
target_include_directories(FW3DocEdit PRIVATE "${textview}")
set_target_properties(FW3DocEdit PROPERTIES OUTPUT_NAME FW3DocumentEdit)
target_link_libraries(FW3DocEdit PRIVATE docedit_core textview_core scintilla lexilla bcrypt)
add_executable(fw3docedit-cli cli.cpp docedit.rc)
set_target_properties(fw3docedit-cli PROPERTIES OUTPUT_NAME fw3docedit)
target_link_libraries(fw3docedit-cli PRIVATE docedit_core)

foreach(target fw3text textview_core fw3_ui docedit_core FW3DocEdit fw3docedit-cli)
    target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4;/permissive->)
endforeach()
foreach(target fw3text FW3DocEdit fw3docedit-cli)
    target_link_options(${target} PRIVATE /OPT:REF /OPT:ICF /MANIFEST:EMBED
        "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/docedit.manifest")
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/docedit.manifest")
endforeach()

find_program(FW3_WIX wix HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 Compress/build/wix-tools")
add_custom_target(FW3DocEditMsi
    COMMAND "${CMAKE_COMMAND}" "-DCONFIG=$<CONFIG>" "-DWIX=${FW3_WIX}"
        "-DBIN=$<TARGET_FILE_DIR:FW3DocEdit>" "-DSTAGING=${CMAKE_CURRENT_BINARY_DIR}"
        "-DLICENSE=${textview}/vendor/lexilla/License.txt"
        "-DPROFILE_LICENSE=${textview}/vendor/scite/License.txt" -P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake"
    DEPENDS FW3DocEdit fw3docedit-cli fw3text VERBATIM)
