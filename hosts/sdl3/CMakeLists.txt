# The parts that tests can use without a window.
add_library(fes_sdl3_support STATIC cli.cpp fs_storage.cpp)
target_include_directories(fes_sdl3_support PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(fes_sdl3_support PUBLIC fes_host_common)
fes_host_target(fes_sdl3_support)

add_executable(fes_sdl3_host main.cpp)
set_target_properties(fes_sdl3_host PROPERTIES OUTPUT_NAME fes)
target_compile_definitions(fes_sdl3_host PRIVATE FES_HOST_VERSION="${PROJECT_VERSION}")
target_link_libraries(fes_sdl3_host PRIVATE fes_sdl3_support)
fes_host_target(fes_sdl3_host)
