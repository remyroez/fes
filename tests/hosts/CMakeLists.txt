# Headless tests of the C++20 hosts.

# Test cartridges are assembled with the C helpers of the core tests.
add_library(fes_host_test_carts STATIC host_carts.c)
target_include_directories(fes_host_test_carts PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(fes_host_test_carts PUBLIC fes_test_util)
fes_target_warnings(fes_host_test_carts)

# fes_add_host_test(<name>) adds the test program <name>, built from <name>.cpp.
function(fes_add_host_test name)
  add_executable(fes_${name} ${name}.cpp)
  target_link_libraries(fes_${name} PRIVATE fes_sdl3_support fes_host_test_carts)
  set_target_properties(
    fes_${name}
    PROPERTIES
      CXX_STANDARD 20
      CXX_STANDARD_REQUIRED ON
      CXX_EXTENSIONS OFF
  )
  fes_target_warnings(fes_${name})
  add_test(NAME fes_${name} COMMAND fes_${name})
  set_tests_properties(fes_${name} PROPERTIES TIMEOUT 300)
endfunction()

fes_add_host_test(test_json)
fes_add_host_test(test_asset_formats)
fes_add_host_test(test_tracker)
fes_add_host_test(test_editors)
fes_add_host_test(test_editors_ui)
fes_add_host_test(test_display_layout)
fes_add_host_test(test_host_logic)
fes_add_host_test(test_fs_storage)
fes_add_host_test(test_session)
fes_add_host_test(test_app_shell)

# The real program: it must not need a display for these.
add_test(NAME fes_cli_help COMMAND fes_sdl3_host --help)
set_tests_properties(fes_cli_help PROPERTIES PASS_REGULAR_EXPRESSION "Usage: fes")
add_test(NAME fes_cli_unknown_option COMMAND fes_sdl3_host --no-such-option)
set_tests_properties(
  fes_cli_unknown_option
  PROPERTIES PASS_REGULAR_EXPRESSION "unknown option: --no-such-option"
)
set_tests_properties(fes_cli_help fes_cli_unknown_option PROPERTIES TIMEOUT 30)

if(FES_WASM_TOOLCHAIN_FOUND)
  add_test(NAME fes_app_shell_nes_suite COMMAND fes_test_app_shell "${fes_nes_suite}")
  set_tests_properties(fes_app_shell_nes_suite PROPERTIES TIMEOUT 300)
endif()
