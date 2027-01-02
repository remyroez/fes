# Everything but the main program, for tests.
add_library(
  fes_sdl3_support
  STATIC
    cart_watcher.cpp
    cli.cpp
    editors/bgm_editor.cpp
    editors/chr_editor.cpp
    editors/edit_ops.cpp
    editors/editor_suite.cpp
    editors/editor_ui.cpp
    editors/packager.cpp
    editors/packager_ui.cpp
    editors/palette_editor.cpp
    editors/sfx_editor.cpp
    editors/sound_preview.cpp
    editors/sound_ui.cpp
    editors/source_export.cpp
    editors/tilemap_editor.cpp
    editors/tracker.cpp
    editors/user_files.cpp
    editors/workspace.cpp
    file_dialogs.cpp
    fs_storage.cpp
)
target_include_directories(fes_sdl3_support PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(fes_sdl3_support PUBLIC fes_host_common fes_pack_lib)
fes_host_target(fes_sdl3_support)

add_executable(fes_sdl3_host main.cpp)
set_target_properties(fes_sdl3_host PROPERTIES OUTPUT_NAME fes)
target_compile_definitions(fes_sdl3_host PRIVATE FES_HOST_VERSION="${PROJECT_VERSION}")
target_link_libraries(fes_sdl3_host PRIVATE fes_sdl3_support)
fes_host_target(fes_sdl3_host)
