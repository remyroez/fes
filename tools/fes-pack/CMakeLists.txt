# Packaging without a user interface, shared by the CLI and the editors of the standalone host.
# Include its headers as "fes-pack/png.h": that name must not hide the one of libpng.
add_library(fes_pack_lib STATIC embed.c names.c output.c png.c)
target_include_directories(fes_pack_lib PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(fes_pack_lib PUBLIC fes::fes)
fes_target_warnings(fes_pack_lib)

if(NOT FES_BUILD_TOOLS AND NOT FES_WEB_BUILDS_DEMOS)
  return()
endif()

fes_node_programs()

add_executable(fes-pack main.c)
target_link_libraries(fes-pack PRIVATE fes_pack_lib)
fes_target_warnings(fes-pack)

# These start the CLI from a script, which cannot run what Emscripten builds.
if(FES_BUILD_TESTS AND NOT EMSCRIPTEN)
  add_executable(fes_pack_test tests/test_pack.c)
  target_link_libraries(fes_pack_test PRIVATE fes::fes)
  fes_target_warnings(fes_pack_test)
  add_dependencies(fes_pack_test fes-pack)
  add_test(
    NAME fes_pack_test
    COMMAND "${CMAKE_COMMAND}" "-DCLI=$<TARGET_FILE:fes-pack>"
            "-DCHECK=$<TARGET_FILE:fes_pack_test>" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli.cmake"
  )

  add_executable(fes_pack_names_test tests/test_names.c)
  target_link_libraries(fes_pack_names_test PRIVATE fes_pack_lib)
  fes_target_warnings(fes_pack_names_test)
  add_test(NAME fes_pack_names_test COMMAND fes_pack_names_test)
endif()
