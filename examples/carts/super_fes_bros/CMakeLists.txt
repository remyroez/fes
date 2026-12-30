if(NOT COMMAND fes_add_cart)
  include(FesCart)
endif()
if(NOT FES_WASM_TOOLCHAIN_FOUND)
  return()
endif()

fes_add_cart(super_fes_bros game.c art.c audio.c)
get_target_property(wasm super_fes_bros FES_CART_FILE)
set(cart "${CMAKE_CURRENT_BINARY_DIR}/super_fes_bros.fes")
add_custom_command(
  OUTPUT "${cart}"
  COMMAND "${CMAKE_COMMAND}" -E copy "${wasm}" "${cart}"
  DEPENDS super_fes_bros "${wasm}"
  VERBATIM
)
set(products "${cart}")
if(TARGET fes-pack)
  add_custom_command(
    OUTPUT "${cart}.png"
    COMMAND fes-pack pack "${cart}" -o "${cart}.png"
    DEPENDS fes-pack "${cart}"
    VERBATIM
  )
  list(APPEND products "${cart}.png")
endif()
add_custom_target(super_fes_bros_package ALL DEPENDS ${products})

if(FES_BUILD_TESTS)
  fes_node_programs()
  add_executable(fes_test_super_fes_bros test_super_fes_bros.c)
  target_link_libraries(fes_test_super_fes_bros PRIVATE fes_test_util)
  fes_target_warnings(fes_test_super_fes_bros)
  add_dependencies(fes_test_super_fes_bros super_fes_bros_package)
  add_test(NAME fes_cart_super_fes_bros COMMAND fes_test_super_fes_bros ${products})
  set_tests_properties(fes_cart_super_fes_bros PROPERTIES TIMEOUT 300)
endif()
