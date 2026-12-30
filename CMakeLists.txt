cmake_minimum_required(VERSION 3.21)

project(
  fes
  VERSION 0.1.0
  DESCRIPTION "FES (Fantasy Entertainment System): NES-inspired fantasy console powered by MOJO-8"
  LANGUAGES C CXX
)

option(FES_BUILD_TESTS "Build FES unit and integration tests" ${PROJECT_IS_TOP_LEVEL})
option(FES_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(
  FES_MOJO8_ALLOW_FETCHCONTENT
  "Fall back to CMake FetchContent if an installed mojo8 package is not found"
  ON
)
set(
  FES_MOJO8_SOURCE_DIR
  ""
  CACHE PATH
  "Optional local path to a mojo-8 source tree (overrides find_package and FetchContent)"
)
set(
  FES_MOJO8_GIT_REPOSITORY
  "https://github.com/remyroez/mojo-8.git"
  CACHE STRING
  "Git repository URL for mojo-8 FetchContent fallback"
)
set(
  FES_MOJO8_GIT_TAG
  "b9ebb7d089f1415db63aa667a1682beb6be5e78d"
  CACHE STRING
  "Pinned Git commit or tag for mojo-8 FetchContent fallback"
)

if(PROJECT_IS_TOP_LEVEL)
  set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
endif()

# Resolve MOJO-8 in priority order:
# 1. Explicit local source tree (FES_MOJO8_SOURCE_DIR) for rapid field-testing against local edits
# 2. Pre-installed CMake package (Nix devShell / CMAKE_PREFIX_PATH) via find_package(mojo8)
# 3. CMake FetchContent pinned to FES_MOJO8_GIT_TAG (for non-Nix / Windows / WebAssembly builds)
if(FES_MOJO8_SOURCE_DIR)
  message(STATUS "FES: using local mojo-8 source tree at ${FES_MOJO8_SOURCE_DIR}")
  add_subdirectory("${FES_MOJO8_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/_deps/mojo8-local")
else()
  find_package(mojo8 0.1 CONFIG QUIET)
  if(mojo8_FOUND)
    message(STATUS "FES: found installed mojo8 ${mojo8_VERSION} (${mojo8_DIR})")
  elseif(FES_MOJO8_ALLOW_FETCHCONTENT)
    message(STATUS "FES: mojo8 package not found; fetching ${FES_MOJO8_GIT_REPOSITORY} @ ${FES_MOJO8_GIT_TAG}")
    include(FetchContent)
    FetchContent_Declare(
      mojo8
      GIT_REPOSITORY "${FES_MOJO8_GIT_REPOSITORY}"
      GIT_TAG "${FES_MOJO8_GIT_TAG}"
    )
    FetchContent_MakeAvailable(mojo8)
  else()
    find_package(mojo8 0.1 CONFIG REQUIRED)
  endif()
endif()

if(FES_BUILD_TESTS)
  include(CTest)
  add_subdirectory(tests)
endif()
