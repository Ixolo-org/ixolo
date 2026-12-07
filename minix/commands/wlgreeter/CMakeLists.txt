# wlgreeter: the login screen wlgreetd(8) runs.  A Qt program, so it is built
# by releasetools/build-desktop.sh with the rest of the desktop rather than by
# the base system's make (minix/commands/Makefile does not list it).
cmake_minimum_required(VERSION 3.16)
project(wlgreeter LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network)
find_package(LayerShellQt REQUIRED)

add_executable(wlgreeter main.cpp)
target_link_libraries(wlgreeter Qt6::Widgets Qt6::Network LayerShellQt::Interface)

install(TARGETS wlgreeter RUNTIME DESTINATION bin)
