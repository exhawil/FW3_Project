if(NOT CONFIG STREQUAL "Release")
    message(FATAL_ERROR "Build FW3TextViewMsi with --config Release.")
endif()

set(licenseFile "${SOURCE}/vendor/md4c/LICENSE.md")
set(lexerLicense "${SOURCE}/vendor/lexilla/License.txt")
set(profileLicense "${SOURCE}/vendor/scite/License.txt")
set(pdfium "${SOURCE}/vendor/pdfium/pdfium.dll")
set(pdfiumLicense "${SOURCE}/vendor/pdfium/PDFIUM-LICENSES.txt")
set(installedBytes 0)
foreach(payload IN ITEMS "${GUI}" "${CLI}" "${licenseFile}" "${lexerLicense}" "${profileLicense}" "${pdfium}" "${pdfiumLicense}")
    file(SIZE "${payload}" bytes)
    math(EXPR installedBytes "${installedBytes} + ${bytes}")
endforeach()
if(installedBytes GREATER 10000000)
    message(FATAL_ERROR "Installed files exceed 10,000,000 bytes: ${installedBytes}")
endif()

set(package "${BUILD}/FW3TextView-Setup.msi")
execute_process(
    COMMAND "${WIX}" build -arch x64 "${SOURCE}/installer.wxs"
        -d "Viewer=${GUI}" -d "CLI=${CLI}" -d "License=${licenseFile}"
        -d "LexerLicense=${lexerLicense}" -d "ProfileLicense=${profileLicense}"
        -d "Pdfium=${pdfium}" -d "PdfiumLicense=${pdfiumLicense}"
        -d "IconFile=${SOURCE}/FW3TextView.ico"
        -o "${package}"
    COMMAND_ERROR_IS_FATAL ANY)
file(SIZE "${package}" packageBytes)
if(packageBytes GREATER 10000000)
    message(FATAL_ERROR "Installer exceeds 10,000,000 bytes: ${packageBytes}")
endif()
# Keep the previous root installer until the new artifact has passed both checks.
file(RENAME "${package}" "${SOURCE}/../FW3TextView-Setup.msi")
message(STATUS "FW3 TextView installed files: ${installedBytes} bytes, installer: ${packageBytes} bytes")
