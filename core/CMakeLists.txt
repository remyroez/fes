add_subdirectory(wamr)

add_library(
  fes_core
  STATIC
    src/assets.c
    src/audio.c
    src/cart.c
    src/core.c
    src/debug.c
    src/hash.c
    src/palette_2c02.c
    src/preview.c
    src/save.c
    src/state.c
    src/video.c
    src/vm_bindings.c
    src/vm_wamr.c
)
add_library(fes::fes ALIAS fes_core)
set_target_properties(fes_core PROPERTIES OUTPUT_NAME fes POSITION_INDEPENDENT_CODE ON)
target_include_directories(fes_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
# mojo8 and WAMR stay private: hosts only ever see fes/*.h.
target_link_libraries(fes_core PRIVATE mojo8::mojo8 fes_wamr)
fes_target_warnings(fes_core)
