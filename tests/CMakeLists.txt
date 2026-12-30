fes_node_programs()

add_executable(fes_mojo8_smoke mojo8_smoke.c)
target_link_libraries(fes_mojo8_smoke PRIVATE mojo8::mojo8)
target_compile_features(fes_mojo8_smoke PRIVATE c_std_11)
set_target_properties(
  fes_mojo8_smoke
  PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
)

if(MSVC)
  target_compile_options(fes_mojo8_smoke PRIVATE /W4)
  if(FES_WARNINGS_AS_ERRORS)
    target_compile_options(fes_mojo8_smoke PRIVATE /WX)
  endif()
else()
  target_compile_options(
    fes_mojo8_smoke
    PRIVATE
      -Wall
      -Wextra
      -Wpedantic
      -Wshadow
      -Wconversion
      -Wstrict-prototypes
  )
  if(FES_WARNINGS_AS_ERRORS)
    target_compile_options(fes_mojo8_smoke PRIVATE -Werror)
  endif()
endif()

add_test(NAME fes_mojo8_smoke COMMAND fes_mojo8_smoke)

add_subdirectory(core)

# The NES compatibility cartridge of docs/spec.md section 9.1 and its headless driver.
if(FES_WASM_TOOLCHAIN_FOUND)
  fes_add_cart(fes_cart_nes_suite carts/nes_suite/nes_suite.c)
  set(fes_nes_suite "${CMAKE_CURRENT_BINARY_DIR}/nes_suite.fes")
  add_custom_command(
    OUTPUT "${fes_nes_suite}"
    COMMAND
      "${CMAKE_COMMAND}" -E copy "$<TARGET_PROPERTY:fes_cart_nes_suite,FES_CART_FILE>"
      "${fes_nes_suite}"
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/fes_cart_nes_suite.wasm" fes_cart_nes_suite
    VERBATIM
  )
  add_custom_target(fes_nes_suite_fes ALL DEPENDS "${fes_nes_suite}")

  add_executable(fes_test_nes_suite carts/nes_suite/test_nes_suite.c)
  target_link_libraries(fes_test_nes_suite PRIVATE fes_test_util)
  fes_target_warnings(fes_test_nes_suite)
  add_test(NAME fes_cart_nes_suite COMMAND fes_test_nes_suite "${fes_nes_suite}")
  set_tests_properties(fes_cart_nes_suite PROPERTIES TIMEOUT 300)
endif()

if(FES_BUILD_SDL3_HOST)
  add_subdirectory(hosts)
endif()
