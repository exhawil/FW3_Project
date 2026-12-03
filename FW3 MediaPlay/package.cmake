if(NOT CONFIG STREQUAL "Release")
    message(FATAL_ERROR "Build FW3MediaPlayMsi with --config Release.")
endif()

set(notices "${SOURCE}/dependencies/THIRD-PARTY-NOTICES.txt")
set(installedBytes 0)
foreach(file "${GUI}" "${CLI}" "${notices}" "${RUNTIME}/avcodec-62.dll" "${RUNTIME}/avutil-60.dll"
        "${RUNTIME}/avformat-62.dll" "${RUNTIME}/swresample-6.dll" "${RUNTIME}/libass-9.dll"
        "${RUNTIME}/fribidi-0.dll" "${SOURCE}/dependencies/ffmpeg-matroska-skip.patch")
    file(SIZE "${file}" bytes)
    math(EXPR installedBytes "${installedBytes} + ${bytes}")
endforeach()
if(installedBytes GREATER 10000000)
    message(FATAL_ERROR "Installed files exceed 10,000,000 bytes: ${installedBytes}")
endif()

set(package "${BUILD}/FW3MediaPlay-Setup.msi")
execute_process(
    COMMAND "${WIX}" build -arch x64 "${SOURCE}/installer.wxs"
        -d "GUI=${GUI}" -d "CLI=${CLI}" -d "Runtime=${RUNTIME}" -d "Notices=${notices}"
        -d "FfmpegPatch=${SOURCE}/dependencies/ffmpeg-matroska-skip.patch"
        -d "IconFile=${SOURCE}/FW3MediaPlay.ico"
        -o "${package}"
    COMMAND_ERROR_IS_FATAL ANY)
file(SIZE "${package}" packageBytes)
if(packageBytes GREATER 10000000)
    message(FATAL_ERROR "Installer exceeds 10,000,000 bytes: ${packageBytes}")
endif()
file(RENAME "${package}" "${SOURCE}/../FW3MediaPlay-Setup.msi")
message(STATUS "FW3 MediaPlay installed files: ${installedBytes} bytes, installer: ${packageBytes} bytes")

