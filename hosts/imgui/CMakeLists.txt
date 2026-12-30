# Dear ImGui (docking branch) with the SDL3 + SDL_Renderer backends, built from pinned sources as the
# external target `fes_imgui`. It is compiled without warnings, and its headers are system headers,
# so FES_WARNINGS_AS_ERRORS only applies to FES's own code.

if(FES_IMGUI_SOURCE_DIR)
  message(STATUS "FES: using local Dear ImGui source tree at ${FES_IMGUI_SOURCE_DIR}")
  set(FES_IMGUI_ROOT "${FES_IMGUI_SOURCE_DIR}")
else()
  include(FetchContent)
  # Dear ImGui has no CMakeLists.txt: only the sources are fetched.
  FetchContent_Declare(
    fes_imgui_src
    GIT_REPOSITORY "${FES_IMGUI_GIT_REPOSITORY}"
    GIT_TAG "${FES_IMGUI_GIT_TAG}"
    SOURCE_SUBDIR fes-sources-only
  )
  FetchContent_MakeAvailable(fes_imgui_src)
  set(FES_IMGUI_ROOT "${fes_imgui_src_SOURCE_DIR}")
endif()

add_library(
  fes_imgui
  STATIC
    "${FES_IMGUI_ROOT}/imgui.cpp"
    "${FES_IMGUI_ROOT}/imgui_draw.cpp"
    "${FES_IMGUI_ROOT}/imgui_tables.cpp"
    "${FES_IMGUI_ROOT}/imgui_widgets.cpp"
    "${FES_IMGUI_ROOT}/misc/cpp/imgui_stdlib.cpp"
    "${FES_IMGUI_ROOT}/backends/imgui_impl_sdl3.cpp"
    "${FES_IMGUI_ROOT}/backends/imgui_impl_sdlrenderer3.cpp"
)
set_target_properties(
  fes_imgui
  PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_include_directories(
  fes_imgui
  SYSTEM PUBLIC "${FES_IMGUI_ROOT}" "${FES_IMGUI_ROOT}/backends"
)
# FES needs neither the demo and debug windows nor their file, imgui_demo.cpp.
target_compile_definitions(
  fes_imgui
  PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS IMGUI_DISABLE_DEMO_WINDOWS IMGUI_DISABLE_DEBUG_TOOLS
)
target_link_libraries(fes_imgui PUBLIC SDL3::SDL3)
if(MSVC)
  target_compile_options(fes_imgui PRIVATE /w)
else()
  target_compile_options(fes_imgui PRIVATE -w)
endif()
