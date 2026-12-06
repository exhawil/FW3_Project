cmake_minimum_required(VERSION 3.21)
project(FW3Transfer VERSION 1.4.49 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(FW3_UI_CORE "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core")
add_library(fw3_ui STATIC "${FW3_UI_CORE}/Fw3Ui.cpp" "${FW3_UI_CORE}/Fw3DocumentUi.cpp"
    "${FW3_UI_CORE}/Fw3Save.cpp" "${FW3_UI_CORE}/Fw3Toast.cpp")
target_include_directories(fw3_ui PUBLIC "${FW3_UI_CORE}")
target_link_libraries(fw3_ui PUBLIC comctl32 ole32 shell32 advapi32 comdlg32)
add_library(transfer STATIC transfer.cpp transfer_records.cpp remote_tls.cpp android_usb.cpp
    relay_client.cpp relay_websocket.cpp Relay/relay_wire.cpp Relay/relay.cpp)
set_source_files_properties(Relay/relay.cpp PROPERTIES COMPILE_DEFINITIONS FW3_RELAY_EMBEDDED)
target_link_libraries(transfer PUBLIC ws2_32 iphlpapi bcrypt crypt32 ncrypt secur32 shell32 ole32 winhttp)
add_executable(FW3Transfer WIN32 window.cpp android_toolbar.cpp transfer.rc)
target_link_libraries(FW3Transfer PRIVATE fw3_ui transfer)
add_executable(fw3lan cli.cpp android_toolbar.cpp transfer.rc)
target_link_libraries(fw3lan PRIVATE transfer fw3_ui)
add_executable(FW3TransferService remote_service.cpp)
target_link_libraries(FW3TransferService PRIVATE advapi32 ole32 userenv)

set(FW3_NVENC_INCLUDE_DIR "" CACHE PATH "Directory containing nv-codec-headers 13.0 headers")
set(FW3_VDD_DIR "" CACHE PATH "Directory containing the signed x64 Virtual Display Driver and its license")
if(FW3_NVENC_INCLUDE_DIR)
    add_library(transfer_remote_video STATIC remote_audio.cpp remote_capture.cpp remote_encoder.cpp remote_decoder.cpp
        remote_display.cpp remote_driver.cpp remote_input.cpp remote_presenter.cpp remote_session.cpp remote_clipboard.cpp)
    target_include_directories(transfer_remote_video PRIVATE "${FW3_NVENC_INCLUDE_DIR}")
    target_link_libraries(transfer_remote_video PUBLIC transfer advapi32 cfgmgr32 d3d11 d3dcompiler dxgi newdev
        mmdevapi runtimeobject setupapi windowsapp)
    target_compile_definitions(transfer_remote_video PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(transfer_remote_video PRIVATE /utf-8 /W4 /permissive-)
    target_sources(FW3Transfer PRIVATE remote_viewer.cpp remote_host_control.cpp)
    target_link_libraries(FW3Transfer PRIVATE transfer_remote_video imm32)
    target_compile_definitions(FW3Transfer PRIVATE FW3_REMOTE_CONTROL)
    target_link_libraries(fw3lan PRIVATE transfer_remote_video)
    target_compile_definitions(fw3lan PRIVATE FW3_REMOTE_CONTROL)
endif()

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
    set(FW3_REMOTE_MSI OFF)
    if(TARGET transfer_remote_video)
        set(FW3_REMOTE_MSI ON)
    endif()
    add_custom_target(FW3TransferMsi
        COMMAND "${CMAKE_COMMAND}" "-DCONFIG=$<CONFIG>" "-DWIX=${FW3_WIX}"
            "-DGUI=$<TARGET_FILE:FW3Transfer>" "-DCLI=$<TARGET_FILE:fw3lan>"
            "-DSERVICE=$<TARGET_FILE:FW3TransferService>"
            "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}" "-DBUILD=${CMAKE_CURRENT_BINARY_DIR}"
            "-DREMOTE=${FW3_REMOTE_MSI}"
            "-DVDD=${FW3_VDD_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake"
        DEPENDS FW3Transfer fw3lan FW3TransferService
        VERBATIM)
endif()
