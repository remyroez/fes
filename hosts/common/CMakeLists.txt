# Shared by every ImGui host (desktop and browser): emulation session, menus, debugger.
add_library(
  fes_host_common
  STATIC
    app_shell.cpp
    apu_view.cpp
    asset_formats.cpp
    audio_output.cpp
    config_file.cpp
    debug_ui.cpp
    display_layout.cpp
    file_io.cpp
    input.cpp
    json.cpp
    ppu_view.cpp
    session.cpp
    settings.cpp
)
target_include_directories(fes_host_common PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(fes_host_common PUBLIC fes::fes fes_imgui SDL3::SDL3)
fes_host_target(fes_host_common)
