cmake_minimum_required(VERSION 3.21)
project(FW3Transfer VERSION 1.3.2 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(FW3_UI_CORE "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core")
add_library(fw3_ui STATIC "${FW3_UI_CORE}/Fw3Ui.cpp" "${FW3_UI_CORE}/Fw3DocumentUi.cpp"
    "${FW3_UI_CORE}/Fw3Save.cpp" "${FW3_UI_CORE}/Fw3Toast.cpp")
target_include_directories(fw3_ui PUBLIC "${FW3_UI_CORE}")
target_link_libraries(fw3_ui PUBLIC comctl32 ole32 shell32 advapi32 comdlg32)
add_library(transfer STATIC transfer.cpp transfer_records.cpp)
target_link_libraries(transfer PUBLIC ws2_32 iphlpapi bcrypt crypt32 shell32 ole32)
add_executable(FW3Transfer WIN32 window.cpp transfer.rc)
target_link_libraries(FW3Transfer PRIVATE fw3_ui transfer)
add_executable(fw3lan cli.cpp transfer.rc)
target_link_libraries(fw3lan PRIVATE transfer)

foreach(target fw3_ui transfer FW3Transfer fw3lan)
    target_compile_definitions(${target} PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
    target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/permissive-;/Gy;/Gw>)
endforeach()
foreach(target FW3Transfer fw3lan)
    target_link_options(${target} PRIVATE /OPT:REF /OPT:ICF)
endforeach()
target_link_options(FW3Transfer PRIVATE
    "/MANIFESTDEPENDENCY:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'")

find_program(FW3_WIX wix HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 Compress/build/wix-tools")
if(FW3_WIX)
    add_custom_target(FW3TransferMsi
        COMMAND "${CMAKE_COMMAND}" "-DCONFIG=$<CONFIG>" "-DWIX=${FW3_WIX}"
            "-DGUI=$<TARGET_FILE:FW3Transfer>" "-DCLI=$<TARGET_FILE:fw3lan>"
            "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}" "-DBUILD=${CMAKE_CURRENT_BINARY_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake"
        DEPENDS FW3Transfer fw3lan
        VERBATIM)
endif()
