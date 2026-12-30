cmake_minimum_required(VERSION 3.28)
project(natui VERSION 0.1.0 LANGUAGES CXX)

# ---- Options ----
set(NATUI_BACKEND "headless" CACHE STRING "Native backend: headless|apple_uikit|android|windows|linux_gtk4")
set_property(CACHE NATUI_BACKEND PROPERTY STRINGS headless apple_uikit android windows linux_gtk4)

set(_natui_valid_backends headless apple_uikit android windows linux_gtk4)
if(NOT NATUI_BACKEND IN_LIST _natui_valid_backends)
  message(FATAL_ERROR "Unsupported NATUI_BACKEND='${NATUI_BACKEND}'. Valid backends: ${_natui_valid_backends}")
endif()

set(NATUI_PLATFORM_VARIANT "" CACHE STRING "Optional platform sub-variant (e.g. ios_sim|maccatalyst|mingw_probe)")
option(NATUI_PREFER_CXX26 "Probe and use C++26 preview flags when supported by the toolchain" ON)
option(NATUI_USE_CCACHE "Use ccache compiler launcher when available" ON)
option(NATUI_BUILD_TESTS "Build the natui test suite" ${PROJECT_IS_TOP_LEVEL})
option(NATUI_BUILD_BENCHMARKS "Build Google Benchmark microbenchmarks" OFF)
option(NATUI_BUILD_XAMLC "Build host natui-xamlc AOT XAML compiler" ${PROJECT_IS_TOP_LEVEL})
option(NATUI_BUILD_EXAMPLES "Build example apps" ${PROJECT_IS_TOP_LEVEL})
option(NATUI_INSTALL "Generate install and export targets" ${PROJECT_IS_TOP_LEVEL})

# Debug-only DevFlow invariant: NEVER enabled by default in Release/MinSizeRel.
if(CMAKE_BUILD_TYPE MATCHES "^(Release|MinSizeRel)$")
  set(_natui_devflow_default OFF)
else()
  set(_natui_devflow_default ON)
endif()
option(NATUI_DEVFLOW "Enable debug-only token-authenticated DevFlow IPC agent" ${_natui_devflow_default})
if(CMAKE_BUILD_TYPE MATCHES "^(Release|MinSizeRel)$" AND NATUI_DEVFLOW)
  message(FATAL_ERROR "NATUI_DEVFLOW must be OFF in ${CMAKE_BUILD_TYPE} builds")
endif()

# ---- Compiler cache ----
if(NATUI_USE_CCACHE AND NOT CMAKE_CXX_COMPILER_LAUNCHER)
  find_program(NATUI_CCACHE_EXE NAMES ccache)
  if(NATUI_CCACHE_EXE)
    set(CMAKE_CXX_COMPILER_LAUNCHER "${NATUI_CCACHE_EXE}")
    set(CMAKE_OBJCXX_COMPILER_LAUNCHER "${NATUI_CCACHE_EXE}")
  endif()
endif()

# ---- Modules ----
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CxxStandard)
natui_configure_cxx_standard()
include(CompilerWarnings)
include(Sanitizers)
include(ClangTidy)
include(PrecompiledHeaders)
include(Packaging)
include(NatuiXaml)

if(NATUI_BACKEND STREQUAL "apple_uikit")
  enable_language(OBJCXX)
  set(CMAKE_OBJCXX_STANDARD 23)
  set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
endif()

# ---- Optional Dependencies ----
if(NATUI_BUILD_TESTS)
  enable_testing()
  find_package(GTest CONFIG QUIET)
  if(NOT GTest_FOUND)
    find_package(GTest QUIET)
  endif()
  if(GTest_FOUND)
    include(GoogleTest)
    message(STATUS "natui tests: GTest found")
  else()
    message(STATUS "natui tests: GTest not available on this toolchain; building standalone probe tests")
  endif()
endif()

if(NATUI_BUILD_BENCHMARKS)
  find_package(benchmark CONFIG REQUIRED)
endif()

if(NATUI_BUILD_XAMLC AND NOT CMAKE_CROSSCOMPILING)
  find_package(pugixml CONFIG QUIET)
  if(NOT pugixml_FOUND)
    find_package(pugixml QUIET)
  endif()
  if(NOT pugixml_FOUND)
    find_path(PUGIXML_INCLUDE_DIR pugixml.hpp)
    find_library(PUGIXML_LIBRARY pugixml)
    if(PUGIXML_INCLUDE_DIR AND PUGIXML_LIBRARY)
      add_library(pugixml::pugixml UNKNOWN IMPORTED)
      set_target_properties(pugixml::pugixml PROPERTIES
        IMPORTED_LOCATION "${PUGIXML_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${PUGIXML_INCLUDE_DIR}")
      set(pugixml_FOUND TRUE)
    endif()
  endif()
endif()

# Host AOT XAML compiler selection (build natively on host, or point NATUI_XAMLC_HOST_BIN when cross-compiling)
set(NATUI_XAMLC_HOST_BIN "" CACHE FILEPATH "Prebuilt host natui-xamlc binary for cross-compilation")
if(NATUI_XAMLC_HOST_BIN)
  set(NATUI_XAMLC_COMMAND "${NATUI_XAMLC_HOST_BIN}")
  set(NATUI_XAMLC_DEPENDS "${NATUI_XAMLC_HOST_BIN}")
elseif(NOT CMAKE_CROSSCOMPILING AND NATUI_BUILD_XAMLC AND pugixml_FOUND)
  set(NATUI_XAMLC_COMMAND "$<TARGET_FILE:natui_xamlc>")
  set(NATUI_XAMLC_DEPENDS natui_xamlc)
endif()

# ---- Helper for per-backend test execution (per-binary, never per-test simulator spawns) ----
function(natui_register_test_binary target)
  if(NATUI_BACKEND STREQUAL "apple_uikit" AND NATUI_PLATFORM_VARIANT STREQUAL "ios_sim")
    add_test(NAME "${target}"
      COMMAND "${CMAKE_SOURCE_DIR}/tools/runners/ios-sim-run.sh" "$<TARGET_FILE:${target}>")
  elseif(NATUI_BACKEND STREQUAL "android")
    add_test(NAME "${target}"
      COMMAND "${CMAKE_SOURCE_DIR}/tools/runners/android-apk-run.sh" "$<TARGET_FILE:${target}>")
  else()
    add_test(NAME "${target}" COMMAND "${target}")
  endif()
endfunction()

# ---- Libraries & Tools ----
add_subdirectory(src/core)
add_subdirectory(src/gfx)
add_subdirectory(src/layout)
add_subdirectory(src/ui)
add_subdirectory(src/os)
add_subdirectory(src/hosting)
if(NATUI_DEVFLOW)
  add_subdirectory(src/devflow)
endif()

# Umbrella target
add_library(natui_umbrella INTERFACE)
add_library(natui::natui ALIAS natui_umbrella)
target_link_libraries(natui_umbrella INTERFACE
  natui_hosting
  natui_os
  natui_ui
  natui_layout
  natui_gfx
  natui_core)
set_target_properties(natui_umbrella PROPERTIES EXPORT_NAME natui)

if(NATUI_BUILD_XAMLC AND NOT CMAKE_CROSSCOMPILING AND pugixml_FOUND)
  add_subdirectory(tools/xamlc)
endif()

if(NATUI_BUILD_TESTS)
  add_subdirectory(tests)
endif()

if(NATUI_BUILD_BENCHMARKS)
  add_subdirectory(benchmarks)
endif()

if(NATUI_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()

if(EXISTS "${CMAKE_SOURCE_DIR}/build/parity_gen/sources.cmake")
  add_subdirectory(tools/parity)
endif()

if(NATUI_INSTALL)
  install(TARGETS natui_umbrella EXPORT natuiTargets)
  natui_install_and_export()
endif()
