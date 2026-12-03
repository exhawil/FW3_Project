if(NOT CONFIG STREQUAL "Release")
    message(FATAL_ERROR "Build FW3TransferMsi with --config Release.")
endif()

file(SIZE "${GUI}" guiBytes)
file(SIZE "${CLI}" cliBytes)
math(EXPR installedBytes "${guiBytes} + ${cliBytes}")
if(installedBytes GREATER 10000000)
    message(FATAL_ERROR "Installed files exceed 10,000,000 bytes: ${installedBytes}")
endif()
set(package "${BUILD}/FW3Transfer-Setup.msi")
execute_process(
    COMMAND "${WIX}" build -arch x64 "${SOURCE}/installer.wxs"
        -ext WixToolset.Firewall.wixext/4.0.6 -d "GUI=${GUI}" -d "CLI=${CLI}"
        -d "IconFile=${SOURCE}/FW3Transfer.ico" -o "${package}"
    COMMAND_ERROR_IS_FATAL ANY)
file(SIZE "${package}" packageBytes)
if(packageBytes GREATER 10000000)
    message(FATAL_ERROR "Installer exceeds 10,000,000 bytes: ${packageBytes}")
endif()
file(RENAME "${package}" "${SOURCE}/../FW3Transfer-Setup.msi")
message(STATUS "FW3 Transfer installed files: ${installedBytes} bytes, installer: ${packageBytes} bytes")
