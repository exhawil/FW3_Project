cmake_minimum_required(VERSION 3.21)
project(FW3Wallpaper VERSION 0.1.24 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(core "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core")
get_filename_component(sdk_bin "${CMAKE_RC_COMPILER}" DIRECTORY)
get_filename_component(sdk_root "[HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows Kits\\Installed Roots;KitsRoot10]" ABSOLUTE)
find_program(FW3_FXC fxc HINTS "${sdk_root}/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64" "${sdk_bin}" "${sdk_bin}/../x64" REQUIRED)
set(shader_headers)
foreach(stage vertex pixel dashboard)
    if(stage STREQUAL vertex)
        set(profile vs_5_0)
        set(symbol clockVertex)
    elseif(stage STREQUAL pixel)
        set(profile ps_5_0)
        set(symbol clockPixel)
    else()
        set(profile ps_5_0)
        set(symbol dashboardPixel)
    endif()
    set(header "${CMAKE_CURRENT_BINARY_DIR}/clock_${stage}.h")
    add_custom_command(OUTPUT "${header}"
        COMMAND "${FW3_FXC}" /nologo /O3 /T ${profile} /E ${stage} /Vn ${symbol} /Fh "${header}"
            "${CMAKE_CURRENT_SOURCE_DIR}/clock.hlsl"
        DEPENDS clock.hlsl VERBATIM)
    list(APPEND shader_headers "${header}")
endforeach()

add_executable(FW3Wallpaper WIN32 main.cpp desktop.cpp clock_renderer.cpp clock_art.cpp settings.cpp wallpaper.rc
    widget_art.cpp widget_data.cpp "${core}/Fw3Ui.cpp" ${shader_headers})
target_link_options(FW3Wallpaper PRIVATE /MANIFEST:EMBED "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/../FW3 UI_Core/controls.manifest")
target_include_directories(FW3Wallpaper PRIVATE "${core}" "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(FW3Wallpaper PRIVATE d3d11 dxgi dcomp gdiplus dwmapi wtsapi32 comctl32 ole32 shell32 advapi32
    pdh winhttp windowsapp)
target_link_options(FW3Wallpaper PRIVATE "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/wallpaper.manifest"
    "/MANIFESTDEPENDENCY:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'")
add_executable(fw3wallpaper-cli cli.cpp wallpaper.rc)
# GUI and CLI share a Windows directory, so their names must differ beyond casing.
set_target_properties(fw3wallpaper-cli PROPERTIES OUTPUT_NAME "fw3wall")
target_link_options(fw3wallpaper-cli PRIVATE "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/wallpaper.manifest")
foreach(target FW3Wallpaper fw3wallpaper-cli)
    target_compile_definitions(${target} PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
        FW3_VERSION_MAJOR=${PROJECT_VERSION_MAJOR} FW3_VERSION_MINOR=${PROJECT_VERSION_MINOR}
        FW3_VERSION_PATCH=${PROJECT_VERSION_PATCH} FW3_VERSION_STRING="${PROJECT_VERSION}")
    target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/WX;/permissive-;/Gy;/Gw>)
    target_link_options(${target} PRIVATE /OPT:REF /OPT:ICF /MANIFEST:EMBED)
endforeach()

find_program(FW3_WIX wix HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../FW3 Compress/build/wix-tools")
if(FW3_WIX)
    add_library(FW3WallpaperInstallerActions MODULE EXCLUDE_FROM_ALL installer_actions.cpp)
    target_compile_definitions(FW3WallpaperInstallerActions PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(FW3WallpaperInstallerActions PRIVATE /utf-8 /W4 /WX /permissive- /Gy /Gw)
    target_link_libraries(FW3WallpaperInstallerActions PRIVATE msi advapi32 shell32 userenv wtsapi32)
    target_link_options(FW3WallpaperInstallerActions PRIVATE /OPT:REF /OPT:ICF)
    # Advertised shortcuts require an .exe-named PE icon source. The installer
    # caches this resource-only file without duplicating the application's code.
    add_library(FW3WallpaperShortcutIcon MODULE EXCLUDE_FROM_ALL wallpaper.rc)
    set_target_properties(FW3WallpaperShortcutIcon PROPERTIES
        LINKER_LANGUAGE CXX PREFIX "" SUFFIX ".exe")
    target_compile_definitions(FW3WallpaperShortcutIcon PRIVATE
        FW3_VERSION_MAJOR=${PROJECT_VERSION_MAJOR} FW3_VERSION_MINOR=${PROJECT_VERSION_MINOR}
        FW3_VERSION_PATCH=${PROJECT_VERSION_PATCH} FW3_VERSION_STRING="${PROJECT_VERSION}")
    target_link_options(FW3WallpaperShortcutIcon PRIVATE /NOENTRY /NODEFAULTLIB /MANIFEST:NO)
    add_custom_target(FW3WallpaperMsi
        COMMAND "${CMAKE_COMMAND}" "-DCONFIG=$<CONFIG>" "-DWIX=${FW3_WIX}"
            "-DGUI=$<TARGET_FILE:FW3Wallpaper>" "-DCLI=$<TARGET_FILE:fw3wallpaper-cli>"
            "-DSHORTCUT_ICON=$<TARGET_FILE:FW3WallpaperShortcutIcon>"
            "-DINSTALLER_ACTIONS=$<TARGET_FILE:FW3WallpaperInstallerActions>"
            "-DVERSION=${PROJECT_VERSION}" "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}"
            "-DBUILD=${CMAKE_CURRENT_BINARY_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake"
        DEPENDS FW3Wallpaper fw3wallpaper-cli FW3WallpaperShortcutIcon FW3WallpaperInstallerActions VERBATIM)
endif()
