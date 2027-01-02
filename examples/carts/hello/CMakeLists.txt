# FesCart sets directory variables, so another directory may have included it without this one
# seeing its result.
if(NOT DEFINED FES_WASM_TOOLCHAIN_FOUND)
  include(FesCart)
endif()
if(NOT FES_WASM_TOOLCHAIN_FOUND)
  return()
endif()

fes_add_cart(hello hello.c)
get_target_property(wasm hello FES_CART_FILE)
set(cart "${CMAKE_CURRENT_BINARY_DIR}/hello.fes")
add_custom_command(
  OUTPUT "${cart}"
  COMMAND "${CMAKE_COMMAND}" -E copy "${wasm}" "${cart}"
  DEPENDS hello "${wasm}"
  VERBATIM
)
add_custom_target(hello_package ALL DEPENDS "${cart}")

if(FES_BUILD_TESTS)
  fes_node_programs()
  add_executable(fes_test_hello test_hello.c)
  target_link_libraries(fes_test_hello PRIVATE fes_test_util)
  fes_target_warnings(fes_test_hello)
  add_dependencies(fes_test_hello hello_package)
  add_test(NAME fes_cart_hello COMMAND fes_test_hello "${cart}")
  set_tests_properties(fes_cart_hello PROPERTIES TIMEOUT 300)
endif()
