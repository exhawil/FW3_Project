cmake_minimum_required(VERSION 3.24)
project(FW3WSL2 VERSION 0.5.67 LANGUAGES CXX RC)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
include(FetchContent)
FetchContent_Declare(webview2
    URL https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/1.0.4370.26/microsoft.web.webview2.1.0.4370.26.nupkg
    DOWNLOAD_NAME webview2.zip
    URL_HASH SHA256=1c0dacac84b70109b3fd42f90c53a0ba942abc3a87590d7a4e0ccd86e4a06cf4)
FetchContent_MakeAvailable(webview2)
set(core "../FW3 UI_Core")
add_library(runtime STATIC runtime.cpp models.cpp browser.cpp probe.cpp layer.cpp)
target_include_directories(runtime PUBLIC "${core}")
target_link_libraries(runtime PUBLIC virtdisk bcrypt winhttp advapi32 windowsapp windowscodecs ole32 shell32)
add_executable(FW3WSL2 WIN32 window.cpp "${core}/Fw3Ui.cpp" "${core}/Fw3Save.cpp" "${core}/Fw3Tabs.cpp" app.rc)
target_link_options(FW3WSL2 PRIVATE /MANIFEST:EMBED "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core/controls.manifest")
set_property(SOURCE app.rc APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/launcher.html")
target_include_directories(FW3WSL2 PRIVATE "${webview2_SOURCE_DIR}/build/native/include" "${webview2_SOURCE_DIR}")
target_link_libraries(FW3WSL2 PRIVATE runtime "${webview2_SOURCE_DIR}/build/native/x64/WebView2LoaderStatic.lib" version shlwapi crypt32)
add_executable(fw3wsl cli.cpp app.rc)
target_link_libraries(fw3wsl PRIVATE runtime)
add_custom_target(dictionary_data
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/dictionary.tsv" "$<TARGET_FILE_DIR:fw3wsl>/dictionary.tsv" VERBATIM)
add_dependencies(FW3WSL2 dictionary_data)
add_dependencies(fw3wsl dictionary_data)
foreach(target runtime FW3WSL2 fw3wsl)
    target_compile_definitions(${target} PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
        FW3_VERSION="${PROJECT_VERSION}" FW3_NUM=${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0)
    target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/permissive-;/Gy;/Gw>)
endforeach()
target_compile_definitions(FW3WSL2 PRIVATE FW3_GUI)
find_program(FW3_WIX wix HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 Compress/build/wix-tools")
if(FW3_WIX)
    add_custom_target(FW3WSL2Msi
        COMMAND "${CMAKE_COMMAND}" "-DCONFIG=$<CONFIG>" "-DWIX=${FW3_WIX}"
            "-DGUI=$<TARGET_FILE:FW3WSL2>" "-DCLI=$<TARGET_FILE:fw3wsl>"
            "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}" "-DBUILD=${CMAKE_CURRENT_BINARY_DIR}"
            "-DVERSION=${PROJECT_VERSION}" -P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake"
        DEPENDS FW3WSL2 fw3wsl VERBATIM)
endif()
