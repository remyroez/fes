add_executable(fes-pack main.c names.c output.c png.c)
target_link_libraries(fes-pack PRIVATE fes::fes)
fes_target_warnings(fes-pack)

if(FES_BUILD_TESTS)
  add_executable(fes_pack_test tests/test_pack.c)
  target_link_libraries(fes_pack_test PRIVATE fes::fes)
  fes_target_warnings(fes_pack_test)
  add_dependencies(fes_pack_test fes-pack)
  add_test(
    NAME fes_pack_test
    COMMAND "${CMAKE_COMMAND}" "-DCLI=$<TARGET_FILE:fes-pack>"
            "-DCHECK=$<TARGET_FILE:fes_pack_test>" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli.cmake"
  )

  add_executable(fes_pack_names_test tests/test_names.c names.c)
  target_include_directories(fes_pack_names_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  fes_target_warnings(fes_pack_names_test)
  add_test(NAME fes_pack_names_test COMMAND fes_pack_names_test)
endif()
