cmake_minimum_required(VERSION 3.21)
project(FW3SystemInfo VERSION 0.5.41 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(FW3_UI_CORE "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core")
add_library(fw3_ui STATIC "${FW3_UI_CORE}/Fw3Ui.cpp" "${FW3_UI_CORE}/Fw3DocumentUi.cpp")
target_include_directories(fw3_ui PUBLIC "${FW3_UI_CORE}")
target_link_libraries(fw3_ui PUBLIC comctl32 ole32 shell32 advapi32)
add_library(systeminfo_core STATIC inventory.cpp sources.cpp services.cpp service_advice.cpp tasks.cpp history.cpp programs.cpp visibility.cpp install_events.cpp storage_cleanup.cpp)
target_sources(systeminfo_core PRIVATE residues.cpp file_audit.cpp startup_baseline.cpp disk_benchmark.cpp network_map.cpp wifi.cpp)
target_include_directories(systeminfo_core PRIVATE "${FW3_UI_CORE}")
target_link_libraries(systeminfo_core PUBLIC advapi32 ole32 oleaut32 shell32 shlwapi taskschd uuid sfc version msi tdh ktmw32)
target_link_libraries(systeminfo_core PUBLIC wintrust crypt32 bcrypt iphlpapi ws2_32 dnsapi wlanapi)
add_executable(FW3SystemInfo WIN32 window.cpp program_ui.cpp benchmark_ui.cpp "${FW3_UI_CORE}/Fw3Save.cpp" systeminfo.rc)
target_link_libraries(FW3SystemInfo PRIVATE systeminfo_core fw3_ui)
add_executable(fw3sysinfo cli.cpp systeminfo.rc)
target_link_libraries(fw3sysinfo PRIVATE systeminfo_core)
foreach(target fw3_ui systeminfo_core FW3SystemInfo fw3sysinfo)
    target_compile_definitions(${target} PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
    target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/permissive-;/Gy;/Gw>)
endforeach()
target_compile_definitions(fw3sysinfo PRIVATE FW3_SYSTEMINFO_VERSION=L"${PROJECT_VERSION}")
foreach(target FW3SystemInfo fw3sysinfo)
    target_link_libraries(${target} PRIVATE delayimp)
    target_link_options(${target} PRIVATE /OPT:REF /OPT:ICF /MANIFEST:EMBED
        /DELAYLOAD:wintrust.dll /DELAYLOAD:crypt32.dll /DELAYLOAD:bcrypt.dll
        "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/compatibility.manifest"
        "/MANIFESTUAC:level='$<IF:$<STREQUAL:${target},fw3sysinfo>,asInvoker,requireAdministrator>' uiAccess='false'")
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/compatibility.manifest")
endforeach()
target_link_options(FW3SystemInfo PRIVATE
    "/MANIFESTDEPENDENCY:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'")

find_program(FW3_WIX wix HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 Compress/build/wix-tools")
if(FW3_WIX)
    add_custom_target(FW3SystemInfoMsi
        COMMAND "${CMAKE_COMMAND}" "-DCONFIG=$<CONFIG>" "-DWIX=${FW3_WIX}"
            "-DGUI=$<TARGET_FILE:FW3SystemInfo>" "-DCLI=$<TARGET_FILE:fw3sysinfo>"
            "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}" "-DBUILD=${CMAKE_CURRENT_BINARY_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake"
        DEPENDS FW3SystemInfo fw3sysinfo
        VERBATIM)
endif()


add_executable(residue_tests EXCLUDE_FROM_ALL residue_tests.cpp program_ui.cpp systeminfo.rc)
target_link_libraries(residue_tests PRIVATE systeminfo_core fw3_ui)
target_compile_definitions(residue_tests PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
target_compile_options(residue_tests PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/permissive-;/Gy>)
target_link_options(residue_tests PRIVATE /OPT:REF
    "/MANIFESTDEPENDENCY:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'")
