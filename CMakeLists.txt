cmake_minimum_required(VERSION 3.20)

project(thistle_web LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(PkgConfig REQUIRED)

pkg_check_modules(
    GTKMM REQUIRED IMPORTED_TARGET gtkmm-3.0
)

pkg_check_modules(
    LAYER_SHELL REQUIRED IMPORTED_TARGET gtk-layer-shell-0
)

add_executable(thistle_web src/main.cpp)

target_link_libraries(thistle_web PRIVATE
    PkgConfig::GTKMM
    PkgConfig::LAYER_SHELL
)
