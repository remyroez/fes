# SDL3 for Emscripten, built from pinned sources: a static SDL3::SDL3 without tests, installation, and
# the parts that FES does not use.

set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
set(SDL_GPU OFF CACHE BOOL "" FORCE)
set(SDL_HAPTIC OFF CACHE BOOL "" FORCE)
set(SDL_SENSOR OFF CACHE BOOL "" FORCE)

if(FES_SDL3_SOURCE_DIR)
  message(STATUS "FES: using local SDL3 source tree at ${FES_SDL3_SOURCE_DIR}")
  add_subdirectory(
    "${FES_SDL3_SOURCE_DIR}" "${PROJECT_BINARY_DIR}/_deps/fes_sdl3-local" EXCLUDE_FROM_ALL
  )
else()
  include(FetchContent)
  FetchContent_Declare(
    fes_sdl3_src
    GIT_REPOSITORY "${FES_SDL3_GIT_REPOSITORY}"
    GIT_TAG "${FES_SDL3_GIT_TAG}"
  )
  FetchContent_MakeAvailable(fes_sdl3_src)
endif()
