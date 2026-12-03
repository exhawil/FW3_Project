if(NOT CONFIG STREQUAL "Release")
    message(FATAL_ERROR "FW3PstConverterZip requires --config Release.")
endif()
set(source_name "libpff-alpha-20261030.tar.gz")
set(source_archive "${DIRECTORY}/${source_name}")
if(EXISTS "${source_archive}")
    file(SHA256 "${source_archive}" actual_hash)
endif()
if(NOT actual_hash STREQUAL SOURCE_HASH)
    file(DOWNLOAD "${SOURCE_URL}" "${source_archive}" EXPECTED_HASH "SHA256=${SOURCE_HASH}")
endif()
file(WRITE "${DIRECTORY}/README.txt" "FW3 PST Converter (Windows x64)

Keep libpff.dll with fw3pstconvert.exe. From a terminal run:
    fw3pstconvert source.pst output.fw3mail

Import the output in FW3 MailClient or run:
    fw3mail import output.fw3mail

The libpff DLL is LGPL-3.0-or-later. Its source and license texts are included.
Source: ${SOURCE_URL}
")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${DESTINATION}.tmp" --format=zip --
    fw3pstconvert.exe libpff.dll README.txt GPL-3.0.txt LGPL-3.0.txt "${source_name}"
    WORKING_DIRECTORY "${DIRECTORY}" COMMAND_ERROR_IS_FATAL ANY)
file(RENAME "${DESTINATION}.tmp" "${DESTINATION}")
