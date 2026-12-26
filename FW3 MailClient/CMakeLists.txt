cmake_minimum_required(VERSION 3.24)
project(FW3MailClient VERSION 1.0.31 LANGUAGES C CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
include(FetchContent)

# FetchContent may leave the archive's outer directory in place when the build path contains brackets.
function(fw3_archive_root output directory outer_directory marker)
    if(NOT EXISTS "${directory}/${marker}")
        set(directory "${directory}/${outer_directory}")
    endif()
    if(NOT EXISTS "${directory}/${marker}")
        message(FATAL_ERROR "Could not find ${marker} in ${directory}.")
    endif()
    set(${output} "${directory}" PARENT_SCOPE)
endfunction()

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
set(fw3_curl_archive curl-8.22.0)
FetchContent_Declare(curl URL "https://curl.se/download/${fw3_curl_archive}.tar.xz"
    URL_HASH SHA256=f7ef3ae8a22e521f289803fe93543eb64c329b58aa73a9e224dfd915a2a5f4f7
    SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(curl)
fw3_archive_root(curl_root "${curl_SOURCE_DIR}" "${fw3_curl_archive}" CMakeLists.txt)
add_subdirectory("${curl_root}" "${curl_BINARY_DIR}")
set(json_header "${CMAKE_CURRENT_BINARY_DIR}/deps/nlohmann/json.hpp")
set(json_hash aaf127c04cb31c406e5b04a63f1ae89369fccde6d8fa7cdda1ed4f32dfc5de63)
set(cached_json_hash "")
if(EXISTS "${json_header}")
    file(SHA256 "${json_header}" cached_json_hash)
endif()
if(NOT cached_json_hash STREQUAL json_hash)
    file(DOWNLOAD https://raw.githubusercontent.com/nlohmann/json/v3.12.0/single_include/nlohmann/json.hpp
        "${json_header}.download" EXPECTED_HASH "SHA256=${json_hash}" TLS_VERIFY ON)
    file(RENAME "${json_header}.download" "${json_header}")
endif()

set(core "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core")
add_library(fw3_mail_store STATIC mail.cpp mime.cpp msg.cpp rtf.cpp "${core}/Fw3MailContacts.cpp")
target_include_directories(fw3_mail_store PRIVATE "${core}")
target_link_libraries(fw3_mail_store PUBLIC winsqlite3 crypt32 bcrypt cabinet shell32 ole32 uuid advapi32)
add_library(fw3_mail_online STATIC gmail.cpp)
target_include_directories(fw3_mail_online PRIVATE "${core}" "${CMAKE_CURRENT_BINARY_DIR}/deps")
target_link_libraries(fw3_mail_online PUBLIC fw3_mail_store PRIVATE CURL::libcurl ws2_32)
add_executable(fw3mail cli.cpp mail.rc)
target_include_directories(fw3mail PRIVATE "${core}")
target_link_libraries(fw3mail PRIVATE fw3_mail_online)
target_compile_definitions(fw3mail PRIVATE FW3_MAIL_VERSION="${PROJECT_VERSION}")
set(mail_targets fw3_mail_store fw3_mail_online fw3mail)
set(mail_executables fw3mail)

option(FW3_BUILD_GUI "Build the desktop application" ON)
if(FW3_BUILD_GUI)
    FetchContent_Declare(webview2
        URL https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/1.0.4370.26/microsoft.web.webview2.1.0.4370.26.nupkg
        DOWNLOAD_NAME webview2-1.0.4370.26.zip
        URL_HASH SHA256=1c0dacac84b70109b3fd42f90c53a0ba942abc3a87590d7a4e0ccd86e4a06cf4)
    FetchContent_MakeAvailable(webview2)
    add_library(fw3_ui STATIC "${core}/Fw3Ui.cpp" "${core}/Fw3DocumentUi.cpp" "${core}/Fw3Save.cpp" "${core}/Fw3Toast.cpp"
        "${core}/Fw3AddressBook.cpp")
    target_include_directories(fw3_ui PUBLIC "${core}")
    target_link_libraries(fw3_ui PUBLIC comctl32 ole32 oleaut32 shell32 advapi32 uuid windowscodecs fw3_mail_store)
    add_executable(FW3MailClient WIN32
        window.cpp mail_preview.cpp mail_images.cpp html_preview.cpp external_images.cpp file_history.cpp
        message_list.cpp folder_destination.cpp server_dialog.cpp mailbox_conversion.cpp mail.rc)
    target_link_options(FW3MailClient PRIVATE "/MANIFESTINPUT:${core}/controls.manifest")
    set(docedit "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 DocEdit")
    target_sources(FW3MailClient PRIVATE "${docedit}/mail_document.cpp" "${docedit}/textview.cpp" "${core}/Fw3ColorPicker.cpp")
    target_include_directories(FW3MailClient PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/deps" "${webview2_SOURCE_DIR}/build/native/include" "${docedit}")
    target_link_libraries(FW3MailClient PRIVATE fw3_mail_online fw3_ui shlwapi version winmm
        "${webview2_SOURCE_DIR}/build/native/x64/WebView2LoaderStatic.lib")
    target_link_options(FW3MailClient PRIVATE
        "/MANIFESTDEPENDENCY:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'")
    list(APPEND mail_targets fw3_ui FW3MailClient)
    list(APPEND mail_executables FW3MailClient)
endif()

set(FW3_GOOGLE_DESKTOP_OAUTH_JSON "" CACHE FILEPATH "Desktop OAuth profile owned by the FW3 distributor")
if(FW3_GOOGLE_DESKTOP_OAUTH_JSON)
    get_filename_component(google_oauth_json "${FW3_GOOGLE_DESKTOP_OAUTH_JSON}" ABSOLUTE
        BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    if(NOT EXISTS "${google_oauth_json}" OR IS_DIRECTORY "${google_oauth_json}")
        message(FATAL_ERROR "The configured Google desktop OAuth profile is not a file.")
    endif()
    file(SIZE "${google_oauth_json}" google_oauth_size)
    if(google_oauth_size GREATER 131072)
        message(FATAL_ERROR "The Google desktop OAuth profile exceeds 128 KiB.")
    endif()
    file(READ "${google_oauth_json}" google_oauth_document)
    foreach(field client_id client_secret)
        string(JSON value_type ERROR_VARIABLE json_error TYPE "${google_oauth_document}" installed "${field}")
        if(json_error OR NOT value_type STREQUAL "STRING")
            message(FATAL_ERROR "Use a Google Cloud Desktop app OAuth profile with an installed.${field} field.")
        endif()
        string(JSON field_value GET "${google_oauth_document}" installed "${field}")
        if(field_value STREQUAL "")
            message(FATAL_ERROR "The Google desktop OAuth profile contains an empty installed.${field} field.")
        endif()
    endforeach()
    unset(google_oauth_document)
    unset(field_value)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${google_oauth_json}")
    file(SHA256 "${google_oauth_json}" google_oauth_hash)
    set(google_oauth_rc "${CMAKE_CURRENT_BINARY_DIR}/google-desktop-oauth.rc")
    file(GENERATE OUTPUT "${google_oauth_rc}" CONTENT
        "// Profile revision ${google_oauth_hash}\nFW3_GOOGLE_DESKTOP_OAUTH RCDATA \"${google_oauth_json}\"\n")
    foreach(target IN LISTS mail_executables)
        target_sources(${target} PRIVATE "${google_oauth_rc}")
    endforeach()
endif()

foreach(target IN LISTS mail_targets)
    target_compile_definitions(${target} PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
    target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/permissive-;/Gy;/Gw>)
endforeach()
foreach(target IN LISTS mail_executables)
    set(mail_executable "${target}.exe")
    set(mail_version_resource "${CMAKE_CURRENT_BINARY_DIR}/${target}-version.rc")
    configure_file(version.rc.in "${mail_version_resource}" @ONLY)
    target_sources(${target} PRIVATE "${mail_version_resource}")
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
            "-DVERSION=${PROJECT_VERSION}"
            "-DGUI=$<TARGET_FILE:FW3MailClient>" "-DCLI=$<TARGET_FILE:fw3mail>" "-DCURL_LICENSE=${curl_root}/COPYING"
            "-DWEBVIEW2_LICENSE=${webview2_SOURCE_DIR}/LICENSE.txt"
            "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}" "-DBUILD=${CMAKE_CURRENT_BINARY_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake"
        DEPENDS FW3MailClient fw3mail VERBATIM)
elseif(FW3_BUILD_GUI)
    message(STATUS "WiX not found. Add wix.exe to PATH or configure -DFW3_WIX=<path-to-wix.exe> to build the MSI.")
endif()
