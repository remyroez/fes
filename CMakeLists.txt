cmake_minimum_required(VERSION 3.21)

project(
  fes
  VERSION 0.1.0
  DESCRIPTION "FES (Fantasy Entertainment System): NES-inspired fantasy console powered by MOJO-8"
  LANGUAGES C CXX
)

# Emscripten builds the browser host, and by default nothing that needs this computer's own SDL3.
if(EMSCRIPTEN)
  set(FES_NATIVE_DEFAULT OFF)
  set(FES_TESTS_DEFAULT OFF)
  set(FES_WEB_DEFAULT ON)
else()
  set(FES_NATIVE_DEFAULT ON)
  set(FES_TESTS_DEFAULT ${PROJECT_IS_TOP_LEVEL})
  set(FES_WEB_DEFAULT OFF)
endif()

option(FES_BUILD_TESTS "Build FES unit and integration tests" ${FES_TESTS_DEFAULT})
option(FES_BUILD_SDL3_HOST "Build the standalone SDL3 + ImGui host" ${FES_NATIVE_DEFAULT})
option(FES_BUILD_WEB_HOST "Build the Emscripten web host" ${FES_WEB_DEFAULT})
option(FES_BUILD_LIBRETRO_CORE "Build the libretro core" ${FES_NATIVE_DEFAULT})
option(FES_BUILD_TOOLS "Build FES CLI tools (fes-pack)" ${FES_NATIVE_DEFAULT})
option(FES_BUILD_EXAMPLES "Build FES example cartridges" ${PROJECT_IS_TOP_LEVEL})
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
  "v0.1.1"
  CACHE STRING
  "Pinned Git commit or tag for mojo-8 FetchContent fallback"
)

# WAMR (wasm-micro-runtime) is resolved in core/wamr/CMakeLists.txt. The commit below is WAMR-2.4.6.
set(
  FES_WAMR_SOURCE_DIR
  ""
  CACHE PATH
  "Optional local path to a wasm-micro-runtime source tree (overrides FetchContent)"
)
set(
  FES_WAMR_GIT_REPOSITORY
  "https://github.com/bytecodealliance/wasm-micro-runtime.git"
  CACHE STRING
  "Git repository URL for WAMR FetchContent"
)
set(
  FES_WAMR_GIT_TAG
  "0fa421193212b3fb45c7f59ec53662cc2851fcc7"
  CACHE STRING
  "Pinned Git commit or tag for WAMR FetchContent"
)
option(FES_WAMR_FAST_INTERP "Use WAMR's fast interpreter instead of the classic one" ON)

# Dear ImGui (docking branch) is resolved in hosts/imgui/CMakeLists.txt, only when a host needs it.
# The commit below is v1.93.1-docking.
set(
  FES_IMGUI_SOURCE_DIR
  ""
  CACHE PATH
  "Optional local path to a Dear ImGui (docking) source tree (overrides FetchContent)"
)
set(
  FES_IMGUI_GIT_REPOSITORY
  "https://github.com/ocornut/imgui.git"
  CACHE STRING
  "Git repository URL for Dear ImGui FetchContent"
)
set(
  FES_IMGUI_GIT_TAG
  "144727fad6ded3055d388dadc4072c9c25ee1891"
  CACHE STRING
  "Pinned Git commit or tag of Dear ImGui's docking branch for FetchContent"
)

# SDL3 for the browser host, resolved in hosts/web/sdl3.cmake. The commit below is release-3.4.22.
# Other hosts use the installed package.
set(
  FES_SDL3_SOURCE_DIR
  ""
  CACHE PATH
  "Optional local path to an SDL3 source tree for the web host (overrides FetchContent)"
)
set(
  FES_SDL3_GIT_REPOSITORY
  "https://github.com/libsdl-org/SDL.git"
  CACHE STRING
  "Git repository URL for SDL3 FetchContent"
)
set(
  FES_SDL3_GIT_TAG
  "4efb4a0d95e8187a77f2574d197e6843e483c5bf"
  CACHE STRING
  "Pinned Git commit or tag for SDL3 FetchContent"
)
set(
  FES_WEB_DEMO_DIR
  ""
  CACHE PATH
  "Optional directory with built demo cartridges for the web host, such as build/debug"
)

if(FES_BUILD_WEB_HOST AND NOT EMSCRIPTEN)
  message(FATAL_ERROR "FES_BUILD_WEB_HOST needs Emscripten: use emcmake or the \"web\" preset")
endif()
if(FES_BUILD_SDL3_HOST AND EMSCRIPTEN)
  message(FATAL_ERROR "FES_BUILD_SDL3_HOST is for desktops: use FES_BUILD_WEB_HOST with Emscripten")
endif()

if(PROJECT_IS_TOP_LEVEL)
  set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(FesNode)
include(FesWarnings)

# Resolve MOJO-8 in priority order:
# 1. Explicit local source tree (FES_MOJO8_SOURCE_DIR) for rapid field-testing against local edits
# 2. Pre-installed CMake package (Nix devShell / CMAKE_PREFIX_PATH) via find_package(mojo8)
# 3. CMake FetchContent pinned to FES_MOJO8_GIT_TAG (for non-Nix / Windows / WebAssembly builds)
if(FES_MOJO8_SOURCE_DIR)
  message(STATUS "FES: using local mojo-8 source tree at ${FES_MOJO8_SOURCE_DIR}")
  add_subdirectory("${FES_MOJO8_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/_deps/mojo8-local")
else()
  find_package(mojo8 0.1.1 CONFIG QUIET)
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
    find_package(mojo8 0.1.1 CONFIG REQUIRED)
  endif()
endif()

if(EMSCRIPTEN)
  # The hosts turn exceptions into error messages, which Emscripten does not support by default.
  add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fwasm-exceptions>)
  add_link_options(-fwasm-exceptions)
endif()

add_subdirectory(core)

if(FES_BUILD_SDL3_HOST OR FES_BUILD_WEB_HOST)
  add_subdirectory(hosts)
endif()

if(FES_BUILD_TESTS)
  include(CTest)
  include(FesCart)
  add_subdirectory(tests)
endif()

# The web host builds its demo cartridges unless it gets built ones.
set(FES_WEB_BUILDS_DEMOS OFF)
if(FES_BUILD_WEB_HOST AND NOT FES_WEB_DEMO_DIR)
  set(FES_WEB_BUILDS_DEMOS ON)
endif()

# Its library also serves the editors of the standalone host, but nothing in hosts/common. The web host
# packs a demo cartridge with the program.
if(FES_BUILD_TOOLS OR FES_BUILD_SDL3_HOST OR FES_WEB_BUILDS_DEMOS)
  add_subdirectory(tools/fes-pack)
endif()

if(FES_BUILD_EXAMPLES OR FES_WEB_BUILDS_DEMOS)
  add_subdirectory(examples/carts/super_fes_bros)
endif()

if(FES_BUILD_EXAMPLES)
  add_subdirectory(examples/carts/hello)
endif()

if(FES_BUILD_LIBRETRO_CORE AND NOT EMSCRIPTEN)
  add_subdirectory(hosts/libretro)
endif()

# Last, because it includes these cartridges.
if(FES_BUILD_WEB_HOST)
  add_subdirectory(hosts/web)
endif()
