cmake_minimum_required(VERSION 3.24)

# The name and app id live here only; code reads them from appinfo.h.
set(FILER_NAME "filer")
set(FILER_DISPLAY_NAME "Filer")
set(FILER_APP_ID "dev.sause.filer")

project(filer VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(FILER_TESTS "Build the tests" ON)
option(FILER_SANITIZE "Build with ASan and UBSan" OFF)

find_package(Qt6 6.12 REQUIRED COMPONENTS Core Concurrent DBus Gui Network Qml Quick QuickControls2 Svg)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-unix-2.0)
pkg_check_modules(ARCHIVE REQUIRED IMPORTED_TARGET libarchive)
pkg_check_modules(HEIF REQUIRED IMPORTED_TARGET libheif)
pkg_check_modules(RAW REQUIRED IMPORTED_TARGET libraw_r)
pkg_check_modules(POPPLER REQUIRED IMPORTED_TARGET poppler-qt6)
find_package(ZLIB REQUIRED)
qt_standard_project_setup(REQUIRES 6.12)

add_library(filer_flags INTERFACE)
target_compile_options(filer_flags INTERFACE -Wall -Wextra)
target_compile_definitions(filer_flags INTERFACE QT_NO_CAST_FROM_ASCII QT_NO_CAST_TO_ASCII)
if(FILER_SANITIZE)
  target_compile_options(filer_flags INTERFACE -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(filer_flags INTERFACE -fsanitize=address,undefined)
endif()

configure_file(cmake/appinfo.h.in ${CMAKE_BINARY_DIR}/generated/appinfo.h @ONLY)

add_subdirectory(core)
add_subdirectory(preview)
add_subdirectory(app)
if(FILER_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
