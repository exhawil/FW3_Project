cmake_minimum_required(VERSION 3.20)
project(FW3TransferLinux VERSION 1.4.168 LANGUAGES CXX)

include(GNUInstallDirs)
find_package(PkgConfig REQUIRED)
find_package(OpenSSL 3.0 REQUIRED)
find_package(Threads REQUIRED)
pkg_check_modules(PORTAL REQUIRED IMPORTED_TARGET gio-unix-2.0)
pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavcodec libavutil libswscale>=9)
find_path(FW3_VA_INCLUDE_DIR va/va.h REQUIRED)
find_library(FW3_VA_LIBRARY NAMES va libva.so.2 REQUIRED)

add_executable(fw3lan main.cpp events.cpp tls.cpp video_lane.cpp desktop.cpp encoder.cpp presence.cpp gdm_display.cpp session_worker.cpp speaker_capture.cpp login_enrollment.cpp)
target_compile_features(fw3lan PRIVATE cxx_std_20)
target_compile_definitions(fw3lan PRIVATE FW3_LINUX_VERSION="${PROJECT_VERSION}")
target_compile_options(fw3lan PRIVATE -Wall -Wextra -Wpedantic)
target_include_directories(fw3lan PRIVATE "${FW3_VA_INCLUDE_DIR}")
target_link_libraries(fw3lan PRIVATE OpenSSL::SSL Threads::Threads PkgConfig::PORTAL PkgConfig::PIPEWIRE
    PkgConfig::FFMPEG "${FW3_VA_LIBRARY}")
configure_file(fw3-transfer-host.service.in fw3-transfer-host.service @ONLY)
configure_file(fw3-transfer-login.service.in fw3-transfer-login.service @ONLY)
install(TARGETS fw3lan RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/fw3-transfer-host.service"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/systemd/user")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/fw3-transfer-login.service"
        DESTINATION "lib/systemd/system" COMPONENT remote-login)
