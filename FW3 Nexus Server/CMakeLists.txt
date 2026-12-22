cmake_minimum_required(VERSION 3.21)
project(FW3NexusServer VERSION 0.1.32 LANGUAGES CXX RC)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(FW3_UI_CORE "../FW3 UI_Core")
add_library(fw3_ui STATIC "${FW3_UI_CORE}/Fw3Ui.cpp" "${FW3_UI_CORE}/Fw3Tabs.cpp" "${FW3_UI_CORE}/Fw3Toast.cpp")
target_include_directories(fw3_ui PUBLIC "${FW3_UI_CORE}")
target_link_libraries(fw3_ui PUBLIC comctl32 ole32 shell32 advapi32)
add_library(nexus_server_control STATIC control.cpp)
target_link_libraries(nexus_server_control PUBLIC bcrypt crypt32)
add_executable(FW3NexusServer WIN32 window.cpp app.rc)
target_link_options(FW3NexusServer PRIVATE /MANIFEST:EMBED "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core/controls.manifest")
target_include_directories(FW3NexusServer PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(FW3NexusServer PRIVATE fw3_ui nexus_server_control comdlg32 windowsapp)
add_executable(fw3nexusctl cli.cpp)
target_link_libraries(fw3nexusctl PRIVATE nexus_server_control)
foreach(target fw3_ui nexus_server_control FW3NexusServer fw3nexusctl)
    target_compile_definitions(${target} PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
    target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/permissive-;/Gy;/Gw>)
endforeach()
target_link_options(FW3NexusServer PRIVATE /MANIFEST:EMBED
    "/MANIFESTDEPENDENCY:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'")
find_program(FW3_WIX wix HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 Compress/build/wix-tools")
if(FW3_WIX)
    add_custom_target(FW3NexusServerMsi
        COMMAND "${CMAKE_COMMAND}" "-DCONFIG=$<CONFIG>" "-DWIX=${FW3_WIX}"
            "-DGUI=$<TARGET_FILE:FW3NexusServer>" "-DCLI=$<TARGET_FILE:fw3nexusctl>"
            "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}" "-DBUILD=${CMAKE_CURRENT_BINARY_DIR}"
            "-DVERSION=${PROJECT_VERSION}" -P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake"
        DEPENDS FW3NexusServer fw3nexusctl VERBATIM)
endif()
