if(NOT CONFIG STREQUAL "Release")
    message(FATAL_ERROR "Build FW3MediaPlayMsi with --config Release.")
endif()

set(notices "${SOURCE}/dependencies/mpv-notice.txt")
set(installedBytes 0)
set(shaderDir "${BUILD}/${CONFIG}/Shaders")
set(payload "")
foreach(shader IN LISTS SHADERS)
    list(APPEND payload "${shaderDir}/${shader}.glsl")
endforeach()
foreach(file ${payload} "${GUI}" "${CLI}" "${notices}")
    file(SIZE "${file}" bytes)
    math(EXPR installedBytes "${installedBytes} + ${bytes}")
endforeach()
if(installedBytes GREATER 10000000)
    message(FATAL_ERROR "Installed files exceed 10,000,000 bytes: ${installedBytes}")
endif()

set(package "${BUILD}/FW3MediaPlay-Setup.msi")
execute_process(
    COMMAND "${WIX}" build -arch x64 "${SOURCE}/installer.wxs"
        -d "GUI=${GUI}" -d "CLI=${CLI}" -d "Notices=${notices}"
        -d "Shaders=${shaderDir}" -d "ShaderList=${SHADERS}"
        -d "IconFile=${SOURCE}/FW3MediaPlay.ico"
        -o "${package}"
    COMMAND_ERROR_IS_FATAL ANY)
file(SIZE "${package}" packageBytes)
if(packageBytes GREATER 10000000)
    message(FATAL_ERROR "Installer exceeds 10,000,000 bytes: ${packageBytes}")
endif()
file(RENAME "${package}" "${SOURCE}/../FW3MediaPlay-Setup.msi")
message(STATUS "FW3 MediaPlay installed files: ${installedBytes} bytes, installer: ${packageBytes} bytes")

