# MINIX synthesised stand-ins for three cmake packages that plasma-workspace
# requires but which upstream ships from kwin and kscreenlocker -- neither of
# which we build (wlcompd replaces kwin; the kscreenlocker greeter is kwin/PAM-
# bound).  This mini-project installs:
#
#   * KWinDBusInterface      -- the KWIN_VIRTUALKEYBOARD_INTERFACE XML (authored
#                               to match kwin's org.kde.kwin.VirtualKeyboard).
#   * ScreenSaverDBusInterface -- the kf6_org.freedesktop.ScreenSaver.xml path.
#   * KScreenLocker          -- KSCREENLOCKER_DBUS_INTERFACES_DIR, the two
#                               screensaver XML, and a tiny no-op KSldApp library
#                               (PW::KScreenLocker) so ksmserver links + runs
#                               (screen locking is inert until a real MINIX lock
#                               backend exists; see docs/ROADMAP.md).
#
# The D-Bus interfaces have no server at runtime (there is no kwin/kscreenlocker
# process), so the proxies plasma-workspace generates from them simply never get
# answers; they build and link, which is what reaching the shell needs.
cmake_minimum_required(VERSION 3.16)
project(MinixPlasmaDBusStubs VERSION 6.3.5 LANGUAGES CXX)

find_package(ECM REQUIRED NO_MODULE)
set(CMAKE_MODULE_PATH ${ECM_MODULE_PATH})
include(KDEInstallDirs)
include(CMakePackageConfigHelpers)

set(QT_MIN_VERSION 6.7.0)
find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS Core)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---- KScreenLocker stub library (PW::KScreenLocker) -----------------------
add_library(KScreenLocker STATIC ksldapp_stub.cpp)
target_link_libraries(KScreenLocker PUBLIC Qt6::Core)
set_target_properties(KScreenLocker PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(KScreenLocker INTERFACE
    "$<INSTALL_INTERFACE:${KDE_INSTALL_INCLUDEDIR}>")

install(TARGETS KScreenLocker EXPORT KScreenLockerTargets
    ARCHIVE DESTINATION ${KDE_INSTALL_LIBDIR})
install(EXPORT KScreenLockerTargets
    DESTINATION "${KDE_INSTALL_CMAKEPACKAGEDIR}/KScreenLocker"
    FILE KScreenLockerTargets.cmake NAMESPACE PW::)
install(FILES ksldapp.h KsldApp
    DESTINATION ${KDE_INSTALL_INCLUDEDIR}/KScreenLocker)

# ---- D-Bus interface XML --------------------------------------------------
# org.freedesktop.ScreenSaver.xml installs under the kf6_ prefix, exactly as
# kscreenlocker does, because that is the name plasma-workspace references.
install(FILES org.freedesktop.ScreenSaver.xml
    DESTINATION ${KDE_INSTALL_DBUSINTERFACEDIR}
    RENAME kf6_org.freedesktop.ScreenSaver.xml)
install(FILES org.kde.screensaver.xml org.kde.kwin.VirtualKeyboard.xml
    DESTINATION ${KDE_INSTALL_DBUSINTERFACEDIR})

# No-op libcanberra API: MINIX has no dlopen/audio, so libcanberra is not built,
# but plasma-workspace calls ca_* unconditionally.  This silent stub header lets
# it compile + link (against the empty Canberra::Canberra stub target).
install(FILES canberra.h DESTINATION ${KDE_INSTALL_INCLUDEDIR})

# ---- cmake package config files -------------------------------------------
function(_install_pkg name)
    configure_package_config_file(${name}Config.cmake.in
        ${CMAKE_CURRENT_BINARY_DIR}/${name}Config.cmake
        INSTALL_DESTINATION "${KDE_INSTALL_CMAKEPACKAGEDIR}/${name}"
        PATH_VARS KDE_INSTALL_DBUSINTERFACEDIR)
    write_basic_package_version_file(
        ${CMAKE_CURRENT_BINARY_DIR}/${name}ConfigVersion.cmake
        VERSION ${PROJECT_VERSION} COMPATIBILITY AnyNewerVersion)
    install(FILES
        ${CMAKE_CURRENT_BINARY_DIR}/${name}Config.cmake
        ${CMAKE_CURRENT_BINARY_DIR}/${name}ConfigVersion.cmake
        DESTINATION "${KDE_INSTALL_CMAKEPACKAGEDIR}/${name}")
endfunction()

_install_pkg(ScreenSaverDBusInterface)
_install_pkg(KWinDBusInterface)
_install_pkg(KScreenLocker)
