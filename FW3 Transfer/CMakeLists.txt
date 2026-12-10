cmake_minimum_required(VERSION 3.21)
project(FW3Transfer VERSION 1.4.145 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
configure_file(transfer_version.rc.in transfer_version.rc @ONLY)
set(FW3_TRANSFER_VERSION_RESOURCE "${CMAKE_CURRENT_BINARY_DIR}/transfer_version.rc")

set(FW3_UI_CORE "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core")
add_library(fw3_ui STATIC "${FW3_UI_CORE}/Fw3Ui.cpp" "${FW3_UI_CORE}/Fw3DocumentUi.cpp"
    "${FW3_UI_CORE}/Fw3Save.cpp" "${FW3_UI_CORE}/Fw3Toast.cpp" "${FW3_UI_CORE}/Fw3Tabs.cpp")
target_include_directories(fw3_ui PUBLIC "${FW3_UI_CORE}")
target_link_libraries(fw3_ui PUBLIC comctl32 ole32 shell32 advapi32 comdlg32)
add_library(transfer STATIC transfer.cpp folder_sync.cpp transfer_records.cpp peer_directory.cpp remote_tls.cpp android_usb.cpp
    relay_client.cpp relay_websocket.cpp wifi_direct.cpp Relay/relay_wire.cpp Relay/relay.cpp)
set_source_files_properties(Relay/relay.cpp PROPERTIES COMPILE_DEFINITIONS FW3_RELAY_EMBEDDED)
target_compile_definitions(transfer PRIVATE FW3_TRANSFER_APP_VERSION="${PROJECT_VERSION}")
target_link_libraries(transfer PUBLIC ws2_32 iphlpapi bcrypt crypt32 ncrypt secur32 shell32 ole32 winhttp windowsapp)
add_executable(FW3Transfer WIN32 window.cpp android_toolbar.cpp transfer.rc "${FW3_TRANSFER_VERSION_RESOURCE}")
target_compile_definitions(FW3Transfer PRIVATE FW3_TRANSFER_APP_VERSION="${PROJECT_VERSION}")
target_link_libraries(FW3Transfer PRIVATE fw3_ui transfer)
add_executable(fw3lan cli.cpp android_toolbar.cpp ssh_enroll.cpp transfer.rc "${FW3_TRANSFER_VERSION_RESOURCE}")
target_link_libraries(fw3lan PRIVATE transfer fw3_ui)
add_executable(FW3TransferService remote_service.cpp "${FW3_TRANSFER_VERSION_RESOURCE}")
target_link_libraries(FW3TransferService PRIVATE advapi32 ole32 userenv user32 wtsapi32)
add_executable(FW3TransferConsent remote_secure_worker.cpp remote_input.cpp "${FW3_TRANSFER_VERSION_RESOURCE}")
target_link_libraries(FW3TransferConsent PRIVATE advapi32 ole32 user32 d3d11 dxgi)
set(FW3_CONSENT_SIGNER "" CACHE STRING "Thumbprint of the trusted Windows code-signing certificate for FW3 Transfer")
if(FW3_CONSENT_SIGNER)
    find_program(FW3_SIGNING_POWERSHELL NAMES pwsh powershell REQUIRED)
endif()

set(FW3_NVENC_INCLUDE_DIR "" CACHE PATH "Directory containing nv-codec-headers 13.0 headers")
set(FW3_NVDEC_INCLUDE_DIR "" CACHE PATH "Directory containing nv-codec-headers 13.1 for the Windows decoder")
set(FW3_NVIDIA_SDK_DIR "$ENV{USERPROFILE}/Documents/FW3 Data/FW3 Transfer/Nvidia Tools" CACHE PATH
    "Directory containing the extracted NVIDIA Optical Flow and RTX Video SDKs")
set(FW3_VDD_DIR "" CACHE PATH "Directory containing the signed x64 Virtual Display Driver and its license")
set(FW3_GAMEPAD_DIR "" CACHE PATH "Directory containing the signed session-scoped gamepad driver and its license")
set(FW3_PACKAGE_OUTPUT_DIR "" CACHE PATH "Optional staging directory for the installer")
if(FW3_GAMEPAD_DIR)
    find_program(FW3_SIGNING_POWERSHELL NAMES pwsh powershell REQUIRED)
endif()
if(FW3_NVENC_INCLUDE_DIR)
    add_library(FW3GameInput SHARED remote_private_input_shim.cpp remote_private_input_shim.def)
    target_compile_definitions(FW3GameInput PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(FW3GameInput PRIVATE /utf-8 /W4 /permissive-)
    target_link_libraries(FW3GameInput PRIVATE user32)
    set_target_properties(FW3GameInput PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/GameInput")
    add_library(transfer_remote_video STATIC remote_audio.cpp remote_capture.cpp remote_encoder.cpp remote_decoder.cpp
        remote_display.cpp remote_driver.cpp remote_input.cpp remote_presenter.cpp remote_session.cpp remote_clipboard.cpp
        remote_secure_desktop.cpp remote_games.cpp remote_gamepad_broker.cpp remote_child_session.cpp remote_private_input.cpp
        remote_host_control.cpp remote_nvidia_video.cpp)
    target_include_directories(transfer_remote_video PRIVATE "${FW3_NVENC_INCLUDE_DIR}")
    if(EXISTS "${FW3_NVIDIA_SDK_DIR}/Optical Flow 5.0.7/NvOFFRUC.h")
        target_include_directories(transfer_remote_video PRIVATE "${FW3_NVIDIA_SDK_DIR}/Optical Flow 5.0.7")
        target_compile_definitions(transfer_remote_video PRIVATE FW3_NVIDIA_FRUC)
    endif()
    if(EXISTS "${FW3_NVIDIA_SDK_DIR}/RTX Video 1.1/nvsdk_ngx_s.lib" AND
       EXISTS "${FW3_NVIDIA_SDK_DIR}/RTX Video 1.1/nvsdk_ngx_helpers_vsr.h")
        target_include_directories(transfer_remote_video SYSTEM PRIVATE "${FW3_NVIDIA_SDK_DIR}/RTX Video 1.1")
        target_compile_definitions(transfer_remote_video PRIVATE FW3_NVIDIA_VSR)
        target_link_libraries(transfer_remote_video PRIVATE "${FW3_NVIDIA_SDK_DIR}/RTX Video 1.1/nvsdk_ngx_s.lib" version)
    endif()
    if(FW3_NVDEC_INCLUDE_DIR)
        set_source_files_properties(remote_decoder.cpp PROPERTIES INCLUDE_DIRECTORIES "${FW3_NVDEC_INCLUDE_DIR}")
    endif()
    target_link_libraries(transfer_remote_video PUBLIC transfer advapi32 cfgmgr32 d3d11 d3dcompiler dxgi newdev
        mmdevapi oleaut32 runtimeobject setupapi taskschd windowsapp wtsapi32 wintrust uuid xinput)
    target_compile_definitions(transfer_remote_video PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
    target_compile_options(transfer_remote_video PRIVATE /utf-8 /W4 /permissive-)
    target_sources(FW3Transfer PRIVATE remote_viewer.cpp)
    target_link_libraries(FW3Transfer PRIVATE transfer_remote_video imm32)
    target_compile_definitions(FW3Transfer PRIVATE FW3_REMOTE_CONTROL)
    target_link_libraries(fw3lan PRIVATE transfer_remote_video)
    target_compile_definitions(fw3lan PRIVATE FW3_REMOTE_CONTROL)
endif()

foreach(target fw3_ui transfer FW3Transfer fw3lan FW3TransferService FW3TransferConsent)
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
    set(FW3_GAME_INPUT_PAYLOAD "")
    set(FW3_GAME_INPUT_DEPENDENCY "")
    if(TARGET transfer_remote_video)
        set(FW3_REMOTE_MSI ON)
        set(FW3_GAME_INPUT_PAYLOAD "$<TARGET_FILE:FW3GameInput>")
        set(FW3_GAME_INPUT_DEPENDENCY FW3GameInput)
    endif()
    add_custom_target(FW3TransferMsi
        COMMAND "${CMAKE_COMMAND}" "-DCONFIG=$<CONFIG>" "-DWIX=${FW3_WIX}"
            "-DGUI=$<TARGET_FILE:FW3Transfer>" "-DCLI=$<TARGET_FILE:fw3lan>"
            "-DSERVICE=$<TARGET_FILE:FW3TransferService>"
            "-DCONSENT=$<TARGET_FILE:FW3TransferConsent>"
            "-DPRIVATE_GAME_INPUT=${FW3_GAME_INPUT_PAYLOAD}"
            "-DCONSENT_SIGNER=${FW3_CONSENT_SIGNER}"
            "-DSIGNING_POWERSHELL=${FW3_SIGNING_POWERSHELL}"
            "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}" "-DBUILD=${CMAKE_CURRENT_BINARY_DIR}"
            "-DREMOTE=${FW3_REMOTE_MSI}"
            "-DVDD=${FW3_VDD_DIR}"
            "-DGAMEPAD_DIR=${FW3_GAMEPAD_DIR}"
            "-DPACKAGE_OUTPUT_DIR=${FW3_PACKAGE_OUTPUT_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake"
        DEPENDS FW3Transfer fw3lan FW3TransferService FW3TransferConsent ${FW3_GAME_INPUT_DEPENDENCY}
        VERBATIM)
endif()
