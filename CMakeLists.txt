# CADCAT: a bare classic-style GUI over the Mitcad model kernel.
#
# The kernel (core/, geometry/, third_party/, cmake/) is a copy of Mitcad
# 0.65.0 (see SOURCE.md); the GUI is app/ and app/ only. The GUI talks to
# the kernel through the generated bridge (mitcad_bridge/lib.h): JSON
# commands and queries, nothing else. Replacing the kernel means replacing
# those four directories and rebuilding; app/ must not need an edit.
cmake_minimum_required(VERSION 3.24)

# MSVC's debug information format from CMAKE_MSVC_DEBUG_INFORMATION_FORMAT
# (the compiler cache below); it has to be set before project().
if(POLICY CMP0141)
  cmake_policy(SET CMP0141 NEW)
endif()

project(CADCAT
  VERSION 0.4.0
  DESCRIPTION "classic-style CAD on the Mitcad kernel"
  LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# ccache for the C++ compiles when it is installed (the machine's cache is
# shared by all projects; paths inside a checkout hash relative to it).
# (Mitcad CMakeLists.txt, kept for the kernel's ~500 C++ files.)
option(CADCAT_COMPILER_CACHE "Compile C++ through ccache when it is installed" ON)
if(CADCAT_COMPILER_CACHE)
  find_program(CCADCAT_CCACHE ccache)
  if(CCADCAT_CCACHE)
    set(CMAKE_CXX_COMPILER_LAUNCHER "${CCADCAT_CCACHE}" "base_dir=${CMAKE_SOURCE_DIR}" "hash_dir=false")
    if(MSVC)
      set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>")
    endif()
  endif()
endif()

include(CTest)
# CADCAT's own tests (ctest -R viewer) always run; the kernel's stay
# behind the BUILD_TESTING cache switch the copied directories use.
enable_testing()
include(FetchContent)

# Builds the Rust crates and generates the CXX bridge (Mitcad's pin).
FetchContent_Declare(Corrosion
  URL https://github.com/corrosion-rs/corrosion/archive/refs/tags/v0.6.1.tar.gz
  URL_HASH SHA256=e9e95b1ee2bad52681f347993fb1a5af5cce458c5ce8a2636c9e476e4babf8e3)
FetchContent_MakeAvailable(Corrosion)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Network PrintSupport Svg LinguistTools)
qt_standard_project_setup()

# The OCCT toolkit libraries the kernel and the viewer link.
find_package(OpenCASCADE CONFIG REQUIRED)
if(OpenCASCADE_VERSION VERSION_LESS 8.0)
  message(FATAL_ERROR "OCCT 8.0 or newer is required, found ${OpenCASCADE_VERSION}")
endif()

# The kernel's CMake reads these Mitcad root settings; CADCAT keeps them
# under their names so the copied directories build unmodified:
#  * MITCAD_HEIF stays OFF (no libheif in the shared vcpkg tree),
#  * the cargo target dir stays inside the build folder (MITCAD_CARGO_TARGET_DIR),
#  * MITCAD_VERSION comes from this project's version.
set(MITCAD_CARGO_TARGET_DIR "" CACHE PATH "A persistent folder for cargo's builds (empty: inside the build folder)")
if(MITCAD_CARGO_TARGET_DIR)
  message(FATAL_ERROR "CADCAT: MITCAD_CARGO_TARGET_DIR is not wired yet; build with it empty")
endif()

add_library(mitcad_warnings INTERFACE)
target_compile_options(mitcad_warnings INTERFACE
  $<$<COMPILE_LANG_AND_ID:CXX,GNU,Clang,AppleClang>:-Wall -Wextra -Wpedantic>
  $<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/W4 /permissive- /utf-8>)

# Windows executables with the UTF-8 code page (mitcad_utf8_code_page).
include(cmake/Utf8CodePage.cmake)
include(cmake/TestBundles.cmake)

# The kernel, then CADCAT's own GUI. The order is Mitcad's (geometry first:
# the Rust bridge links mitcad_geometry's library).
add_subdirectory(geometry)
add_subdirectory(core)
add_subdirectory(app)
# Modeleta's new GUI, built beside the inherited one (docs/PROHLIZEC.md)
add_subdirectory(ui)
