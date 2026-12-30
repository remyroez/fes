add_library(fes_test_util STATIC sound_banks.c test_util.c)
target_include_directories(fes_test_util PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(fes_test_util PUBLIC fes::fes)
fes_target_warnings(fes_test_util)

# fes_add_core_test(<name> [<source>...]) adds the test program <name>, built from <name>.c.
function(fes_add_core_test name)
  add_executable(fes_${name} ${name}.c ${ARGN})
  target_link_libraries(fes_${name} PRIVATE fes_test_util)
  fes_target_warnings(fes_${name})
  add_test(NAME fes_${name} COMMAND fes_${name})
  set_tests_properties(fes_${name} PROPERTIES TIMEOUT 300)
endfunction()

fes_add_core_test(test_cart)
fes_add_core_test(test_vm)
fes_add_core_test(test_video)
fes_add_core_test(test_audio)
fes_add_core_test(test_preview)
fes_add_core_test(test_save)
fes_add_core_test(test_state)
fes_add_core_test(test_sdk sdk_values.c)

# These also use internal helpers such as fes_crc32().
foreach(name IN ITEMS test_cart test_preview test_state)
  target_include_directories(fes_${name} PRIVATE "${PROJECT_SOURCE_DIR}/core/src")
  target_link_libraries(fes_${name} PRIVATE mojo8::mojo8)
endforeach()

add_executable(fes_test_headers headers.cpp)
target_link_libraries(fes_test_headers PRIVATE fes::fes)
set_target_properties(
  fes_test_headers
  PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
fes_target_warnings(fes_test_headers)
add_test(NAME fes_test_headers COMMAND fes_test_headers)

# Cartridges written with sdk/c/fes.h.
if(FES_WASM_TOOLCHAIN_FOUND)
  fes_add_cart(fes_cart_sdk_check carts/sdk_check.c)
  fes_add_cart(fes_cart_torture carts/torture.c)
  add_test(
    NAME fes_cart_sdk_check
    COMMAND fes_test_sdk "$<TARGET_PROPERTY:fes_cart_sdk_check,FES_CART_FILE>"
  )
  add_test(
    NAME fes_cart_torture
    COMMAND fes_test_state "$<TARGET_PROPERTY:fes_cart_torture,FES_CART_FILE>"
  )
  set_tests_properties(fes_cart_torture PROPERTIES TIMEOUT 300)
endif()
