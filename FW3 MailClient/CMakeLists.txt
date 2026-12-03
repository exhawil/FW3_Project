cmake_minimum_required(VERSION 3.24)
project(FW3MailClient VERSION 0.9.40 LANGUAGES C CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
include(FetchContent)
set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(BUILD_LIBCURL_DOCS OFF CACHE BOOL "" FORCE)
set(BUILD_MISC_DOCS OFF CACHE BOOL "" FORCE)
set(CURL_ENABLE_EXPORT_TARGET OFF CACHE BOOL "" FORCE)
set(CURL_USE_SCHANNEL ON CACHE BOOL "" FORCE)
set(CURL_USE_OPENSSL OFF CACHE BOOL "" FORCE)
set(CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)
set(CURL_ZLIB OFF CACHE STRING "" FORCE)
set(CURL_DISABLE_IMAP OFF CACHE BOOL "" FORCE)
set(CURL_DISABLE_POP3 OFF CACHE BOOL "" FORCE)
foreach(protocol DICT FILE FTP GOPHER IPFS LDAP LDAPS MQTT RTSP SMB TELNET TFTP WEBSOCKETS)
    set(CURL_DISABLE_${protocol} ON CACHE BOOL "" FORCE)
endforeach()
FetchContent_Declare(curl URL https://curl.se/download/curl-8.22.0.tar.xz
    URL_HASH SHA256=f7ef3ae8a22e521f289803fe93543eb64c329b58aa73a9e224dfd915a2a5f4f7)
FetchContent_MakeAvailable(curl)
set(json_header "${CMAKE_CURRENT_BINARY_DIR}/deps/nlohmann/json.hpp")
if(NOT EXISTS "${json_header}")
    file(DOWNLOAD https://raw.githubusercontent.com/nlohmann/json/v3.12.0/single_include/nlohmann/json.hpp
        "${json_header}" EXPECTED_HASH SHA256=aaf127c04cb31c406e5b04a63f1ae89369fccde6d8fa7cdda1ed4f32dfc5de63)
endif()

set(core "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core")
add_library(fw3_mail_store STATIC mail.cpp mime.cpp msg.cpp rtf.cpp "${core}/Fw3MailContacts.cpp")
target_include_directories(fw3_mail_store PRIVATE "${core}")
target_link_libraries(fw3_mail_store PUBLIC winsqlite3 crypt32 bcrypt cabinet shell32 ole32 uuid)
add_library(fw3_mail_online STATIC gmail.cpp)
target_include_directories(fw3_mail_online PRIVATE "${core}" "${CMAKE_CURRENT_BINARY_DIR}/deps")
target_link_libraries(fw3_mail_online PUBLIC fw3_mail_store PRIVATE CURL::libcurl ws2_32)
add_executable(fw3mail cli.cpp mail.rc)
target_include_directories(fw3mail PRIVATE "${core}")
target_link_libraries(fw3mail PRIVATE fw3_mail_online)
set(mail_targets fw3_mail_store fw3_mail_online fw3mail)
set(mail_executables fw3mail)

option(FW3_BUILD_GUI "Build the desktop application" ON)
if(FW3_BUILD_GUI)
    add_library(fw3_ui STATIC "${core}/Fw3Ui.cpp" "${core}/Fw3DocumentUi.cpp" "${core}/Fw3Save.cpp"
        "${core}/Fw3AddressBook.cpp")
    target_include_directories(fw3_ui PUBLIC "${core}")
    target_link_libraries(fw3_ui PUBLIC comctl32 ole32 oleaut32 shell32 advapi32 uuid windowscodecs fw3_mail_store)
    add_executable(FW3MailClient WIN32 window.cpp mail_preview.cpp mail_images.cpp file_history.cpp message_list.cpp server_dialog.cpp mail.rc)
    target_link_libraries(FW3MailClient PRIVATE fw3_mail_online fw3_ui)
    target_link_options(FW3MailClient PRIVATE
        "/MANIFESTDEPENDENCY:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'")
    list(APPEND mail_targets fw3_ui FW3MailClient)
    list(APPEND mail_executables FW3MailClient)
endif()

foreach(target IN LISTS mail_targets)
    target_compile_definitions(${target} PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
    target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/permissive-;/Gy;/Gw>)
endforeach()
foreach(target IN LISTS mail_executables)
    target_link_options(${target} PRIVATE /OPT:REF /OPT:ICF /MANIFEST:EMBED
        "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/mail.manifest")
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/mail.manifest")
endforeach()

option(FW3_BUILD_PST_CONVERTER "Build the separately distributed PST converter" OFF)
if(FW3_BUILD_PST_CONVERTER)
    add_subdirectory(converter)
endif()

find_program(FW3_WIX wix HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 Compress/build/wix-tools")
if(FW3_WIX AND FW3_BUILD_GUI)
    add_custom_target(FW3MailClientMsi
        COMMAND "${CMAKE_COMMAND}" "-DCONFIG=$<CONFIG>" "-DWIX=${FW3_WIX}"
            "-DGUI=$<TARGET_FILE:FW3MailClient>" "-DCLI=$<TARGET_FILE:fw3mail>" "-DCURL_LICENSE=${curl_SOURCE_DIR}/COPYING"
            "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}" "-DBUILD=${CMAKE_CURRENT_BINARY_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake"
        DEPENDS FW3MailClient fw3mail VERBATIM)
endif()
