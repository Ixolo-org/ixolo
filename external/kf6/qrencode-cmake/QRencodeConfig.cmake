# MINIX-provided CMake package config for libqrencode.
#
# Upstream libqrencode installs only a pkg-config file; KF6Prison finds it through
# its bundled (private, non-installed) cmake/FindQRencode.cmake, so a static
# consumer of KF6::Prison (e.g. plasma-workspace) cannot recreate the
# QRencode::QRencode target that leaks into Prison's static link interface.
# Installing this config makes QRencode a first-class package: find_package(
# QRencode) / find_dependency(QRencode) works in CONFIG mode for everyone.
get_filename_component(_qrencode_prefix "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

if(NOT TARGET QRencode::QRencode)
    add_library(QRencode::QRencode STATIC IMPORTED)
    set_target_properties(QRencode::QRencode PROPERTIES
        IMPORTED_LOCATION "${_qrencode_prefix}/lib/libqrencode.a"
        INTERFACE_INCLUDE_DIRECTORIES "${_qrencode_prefix}/include")
endif()

set(QRencode_FOUND TRUE)
set(QRENCODE_FOUND TRUE)
set(QRENCODE_LIBRARIES QRencode::QRencode)
set(QRENCODE_INCLUDE_DIRS "${_qrencode_prefix}/include")
unset(_qrencode_prefix)
