cmake_minimum_required(VERSION 3.20)

project(FirShell LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(GNUInstallDirs)

find_package(PkgConfig REQUIRED)
find_package(CURL REQUIRED)
find_package(nlohmann_json REQUIRED)
find_package(tomlplusplus REQUIRED)


pkg_check_modules(
    GTKMM REQUIRED IMPORTED_TARGET gtkmm-3.0
)

pkg_check_modules(
    LAYER_SHELL REQUIRED IMPORTED_TARGET gtk-layer-shell-0
)

file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)

file(GLOB_RECURSE HEADERS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/include/*.hpp"
)

add_executable(fir ${SOURCES} ${HEADERS})

target_include_directories(fir PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)


target_link_libraries(fir PRIVATE
    PkgConfig::GTKMM
    PkgConfig::LAYER_SHELL
    tomlplusplus::tomlplusplus
    nlohmann_json::nlohmann_json
    CURL::libcurl
)

install(TARGETS fir RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES default.toml style.css DESTINATION ${CMAKE_INSTALL_DATADIR}/firshell)
