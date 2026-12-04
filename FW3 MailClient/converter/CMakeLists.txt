set(pff_version 20261030)
set(pff_url "https://github.com/libyal/libpff/releases/download/${pff_version}/libpff-alpha-${pff_version}.tar.gz")
set(pff_hash 2952002c43e02075f86f0ee3456f251796f03c59f411fab8acff1fa5797c04d1)
FetchContent_Declare(pff_source
    URL "${pff_url}" URL_HASH "SHA256=${pff_hash}"
    SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(pff_source)

fw3_archive_root(pff_root "${pff_source_SOURCE_DIR}" "libpff-${pff_version}" include/libpff.h)
string(REGEX REPLACE "(\\[|\\])" "[\\1]" pff_glob_root "${pff_root}")
set(pff_libraries libcerror libcthreads libcdata libclocale libcnotify libcsplit libuna
    libcfile libcpath libbfio libfcache libfdata libfdatetime libfguid libfvalue libfwnt libfmapi libpff)
add_library(fw3_pff SHARED)
set_target_properties(fw3_pff PROPERTIES OUTPUT_NAME libpff)
target_include_directories(fw3_pff PUBLIC "${pff_root}/include" PRIVATE "${pff_root}/common")
target_compile_definitions(fw3_pff PRIVATE LIBPFF_DLL_EXPORT _CRT_SECURE_NO_WARNINGS UNICODE _UNICODE WINVER=0x0A00)
target_compile_definitions(fw3_pff INTERFACE LIBPFF_DLL_IMPORT)
foreach(library IN LISTS pff_libraries)
    file(GLOB sources CONFIGURE_DEPENDS "${pff_glob_root}/${library}/*.c")
    if(NOT sources)
        message(FATAL_ERROR "No libpff sources found in ${pff_root}/${library}.")
    endif()
    target_sources(fw3_pff PRIVATE ${sources})
    target_include_directories(fw3_pff PRIVATE "${pff_root}/${library}")
    if(NOT library STREQUAL "libpff")
        string(TOUPPER "${library}" uppercase)
        target_compile_definitions(fw3_pff PRIVATE "HAVE_LOCAL_${uppercase}=1")
    endif()
endforeach()

add_executable(fw3pstconvert convert.cpp ../mail.rc)
target_link_libraries(fw3pstconvert PRIVATE fw3_mail_store fw3_pff)
target_compile_definitions(fw3pstconvert PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(fw3pstconvert PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/permissive->)
target_link_options(fw3pstconvert PRIVATE "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/../mail.manifest")
add_custom_command(TARGET fw3pstconvert POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${pff_root}/COPYING" "$<TARGET_FILE_DIR:fw3pstconvert>/GPL-3.0.txt"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${pff_root}/COPYING.LESSER" "$<TARGET_FILE_DIR:fw3pstconvert>/LGPL-3.0.txt")

add_custom_target(FW3PstConverterZip
    COMMAND "${CMAKE_COMMAND}" "-DCONFIG=$<CONFIG>" "-DDIRECTORY=$<TARGET_FILE_DIR:fw3pstconvert>"
        "-DDESTINATION=${CMAKE_BINARY_DIR}/FW3PstConverter.zip" "-DSOURCE_URL=${pff_url}" "-DSOURCE_HASH=${pff_hash}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake"
    DEPENDS fw3pstconvert VERBATIM)
