cmake_minimum_required(VERSION 3.24)
project(FW3Guard VERSION 0.2.86 LANGUAGES C CXX RC)

set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
set(LIBDEFLATE_BUILD_SHARED_LIB OFF)
set(LIBDEFLATE_BUILD_GZIP OFF)
set(LIBDEFLATE_ZLIB_SUPPORT OFF)
add_subdirectory("../FW3 Compress/vendor/libdeflate" libdeflate EXCLUDE_FROM_ALL)
unset(CMAKE_POLICY_DEFAULT_CMP0077)

add_library(guard_core STATIC native/accelerator.cpp native/filter_policy.cpp native/filter_feed.cpp native/connect_request.cpp native/cloudflare_dns.cpp
    native/loopback_proxy.cpp native/schannel_stream.cpp native/https_inspection.cpp native/windows_proxy.cpp
    native/proxy_journal.cpp native/protection.cpp native/preferences.cpp native/inspection_identity.cpp native/youtube_player.cpp
    native/network_settings.cpp native/adblock_detection.cpp native/block_history.cpp native/app_ports.cpp native/startup.cpp
    native/network_filter.cpp native/kakao_banner.cpp native/ai_detection.cpp)
target_compile_features(guard_core PUBLIC cxx_std_20)
target_include_directories(guard_core PUBLIC native)
target_compile_definitions(guard_core PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN SECURITY_WIN32)
target_compile_options(guard_core PRIVATE /utf-8 /W4 /permissive-)
target_link_libraries(guard_core PRIVATE libdeflate_static amsi ws2_32 powrprof winhttp dnsapi secur32 crypt32 wininet shell32 ole32 advapi32 ncrypt bcrypt cryptui iphlpapi version oleaut32)

add_executable(fw3guard native/cli.cpp)
target_compile_definitions(fw3guard PRIVATE NOMINMAX)
target_compile_options(fw3guard PRIVATE /utf-8 /W4 /permissive-)
target_link_libraries(fw3guard PRIVATE guard_core)

set(FW3_UI_CORE "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core")
add_library(fw3_ui STATIC "${FW3_UI_CORE}/Fw3Ui.cpp" "${FW3_UI_CORE}/Fw3DocumentUi.cpp")
target_compile_features(fw3_ui PUBLIC cxx_std_20)
target_include_directories(fw3_ui PUBLIC "${FW3_UI_CORE}")
target_link_libraries(fw3_ui PUBLIC comctl32 ole32 shell32 advapi32)
target_compile_options(fw3_ui PRIVATE /utf-8 /W4 /permissive- /Gy /Gw)
target_compile_definitions(fw3_ui PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
add_executable(FW3GuardApp WIN32 native/window.cpp native/guard.rc)
target_link_options(FW3GuardApp PRIVATE /MANIFEST:EMBED "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core/controls.manifest")
target_link_libraries(FW3GuardApp PRIVATE guard_core fw3_ui comdlg32 ole32)
target_compile_definitions(FW3GuardApp PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(FW3GuardApp PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/permissive-;/Gy;/Gw>)
target_link_options(FW3GuardApp PRIVATE /OPT:REF /OPT:ICF
    "/MANIFESTDEPENDENCY:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'")

find_program(FW3_WIX wix HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 Compress/build/wix-tools")
if(FW3_WIX)
    add_custom_target(FW3GuardMsi
        COMMAND "${CMAKE_COMMAND}" "-DCONFIG=$<CONFIG>" "-DWIX=${FW3_WIX}"
            "-DAI=$<TARGET_FILE:FW3GuardAI>" "-DGUI=$<TARGET_FILE:FW3GuardApp>" "-DCLI=$<TARGET_FILE:fw3guard>"
            "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}" "-DBUILD=${CMAKE_CURRENT_BINARY_DIR}"
            "-DVERSION=${PROJECT_VERSION}" -P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake"
        DEPENDS FW3GuardApp fw3guard FW3GuardAI
        VERBATIM)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(GuardAcceleratorTests native/accelerator_tests.cpp)
    target_compile_definitions(GuardAcceleratorTests PRIVATE SECURITY_WIN32 WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    target_compile_options(GuardAcceleratorTests PRIVATE /utf-8 /W4 /permissive-)
    target_link_libraries(GuardAcceleratorTests PRIVATE guard_core)
    add_executable(FW3GuardCoreTests native/core_tests.cpp)
    target_compile_options(FW3GuardCoreTests PRIVATE /utf-8 /W4 /permissive-)
    target_link_libraries(FW3GuardCoreTests PRIVATE guard_core)
    add_test(NAME FW3GuardCoreTests COMMAND FW3GuardCoreTests)
endif()
add_subdirectory(ai)
