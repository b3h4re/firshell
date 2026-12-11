cmake_minimum_required(VERSION 3.20)

project(FirShell LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(GNUInstallDirs)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SENTENCEPIECE REQUIRED IMPORTED_TARGET sentencepiece)
# SentencePiece exposes Abseil status methods in its public API.
# Its pkg-config metadata may omit this dependency.
find_package(absl CONFIG REQUIRED)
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


target_compile_definitions(fir PRIVATE
    FIR_TOKENIZER_MODEL="${CMAKE_INSTALL_FULL_DATADIR}/firshell/tokenizer/fir-token-1.model"
    FIR_TOKENIZER_SOURCE_MODEL="${CMAKE_CURRENT_SOURCE_DIR}/tokenizer/fir-token-1.model"
)

target_link_libraries(fir PRIVATE
    PkgConfig::SENTENCEPIECE
    absl::status
    PkgConfig::GTKMM
    PkgConfig::LAYER_SHELL
    tomlplusplus::tomlplusplus
    nlohmann_json::nlohmann_json
    CURL::libcurl
)

install(TARGETS fir RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES default.toml style.css DESTINATION ${CMAKE_INSTALL_DATADIR}/firshell)

install(FILES tokenizer/fir-token-1.model tokenizer/fir-token-1.vocab
    DESTINATION ${CMAKE_INSTALL_DATADIR}/firshell/tokenizer)
