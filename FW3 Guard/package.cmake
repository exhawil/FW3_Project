if(NOT CONFIG STREQUAL "Release")
    message(FATAL_ERROR "Build FW3GuardMsi with --config Release.")
endif()

file(SIZE "${GUI}" guiBytes)
file(SIZE "${CLI}" cliBytes)
set(libdeflateNotice "${SOURCE}/../FW3 Compress/vendor/libdeflate/COPYING")
file(SIZE "${libdeflateNotice}" noticeBytes)
math(EXPR installedBytes "${guiBytes} + ${cliBytes} + ${noticeBytes}")
include("${SOURCE}/ai/package.cmake")
if(installedBytes GREATER 10000000)
    message(FATAL_ERROR "Installed files exceed 10,000,000 bytes: ${installedBytes}")
endif()

set(package "${BUILD}/FW3Guard-Setup.msi")
execute_process(
    COMMAND "${WIX}" build -arch x64 "${SOURCE}/installer.wxs" "${SOURCE}/ai/installer.wxs"
        -d "EXE=${AI}" -d "Source=${SOURCE}/ai" -d "Ext=${SOURCE}/extension" -d "Notice=${SOURCE}/ai/NOTICE.txt"
        -d "GUI=${GUI}" -d "CLI=${CLI}" -d "Version=${VERSION}"
        -d "IconFile=${SOURCE}/FW3Guard.ico" -d "LibdeflateNotice=${libdeflateNotice}" -o "${package}"
    COMMAND_ERROR_IS_FATAL ANY)
file(SIZE "${package}" packageBytes)
if(packageBytes GREATER 10000000)
    message(FATAL_ERROR "Installer exceeds 10,000,000 bytes: ${packageBytes}")
endif()

file(RENAME "${package}" "${SOURCE}/../FW3Guard-Setup.msi")
file(REMOVE "${SOURCE}/../FW3GuardAI-Setup.msi")
message(STATUS "FW3 Guard installed files: ${installedBytes} bytes, installer: ${packageBytes} bytes")
