# The browser host: fes.html, fes.js, and fes.wasm, which includes the demo cartridges. Any web server
# can deliver them; no special headers are needed.

# The demos: built here, or taken from FES_WEB_DEMO_DIR.
set(demo_dir "${CMAKE_CURRENT_BINARY_DIR}/demos")
set(demo_sources)
if(FES_WEB_DEMO_DIR)
  # The subdirectories are those of a build directory of the desktop version. Without a cache, so that
  # another FES_WEB_DEMO_DIR counts.
  unset(demo_nes_suite)
  unset(demo_super_fes_bros)
  find_file(
    demo_nes_suite nes_suite.fes
    PATHS "${FES_WEB_DEMO_DIR}"
    PATH_SUFFIXES tests
    NO_CACHE NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH REQUIRED
  )
  find_file(
    demo_super_fes_bros super_fes_bros.fes.png
    PATHS "${FES_WEB_DEMO_DIR}"
    PATH_SUFFIXES examples/carts/super_fes_bros
    NO_CACHE NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH REQUIRED
  )
  set(demo_sources "${demo_nes_suite}" "${demo_super_fes_bros}")
elseif(TARGET super_fes_bros_package)
  include(FesCart)
  # The linker writes the name into the cartridge. With another one than in tests/CMakeLists.txt, its
  # hash would differ, and states from the desktop version would not load.
  if(NOT TARGET fes_cart_nes_suite)
    fes_add_cart(fes_cart_nes_suite "${PROJECT_SOURCE_DIR}/tests/carts/nes_suite/nes_suite.c")
  endif()
  get_target_property(nes_suite fes_cart_nes_suite FES_CART_FILE)
  set(
    demo_sources
    "${nes_suite}"
    "${PROJECT_BINARY_DIR}/examples/carts/super_fes_bros/super_fes_bros.fes.png"
  )
else()
  message(WARNING "FES: the web host gets no demo cartridges; set FES_WEB_DEMO_DIR to include them")
endif()

set(demos)
foreach(source IN LISTS demo_sources)
  # A file without a rule must exist already; the other one is built by fes_add_cart().
  if(source MATCHES "\\.png$")
    set(demo "${demo_dir}/super_fes_bros.fes.png")
  else()
    set(demo "${demo_dir}/nes_suite.fes")
  endif()
  add_custom_command(
    OUTPUT "${demo}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${demo_dir}"
    COMMAND "${CMAKE_COMMAND}" -E copy "${source}" "${demo}"
    DEPENDS "${source}"
    VERBATIM
  )
  list(APPEND demos "${demo}")
endforeach()
add_custom_target(fes_web_demos DEPENDS ${demos})
if(demos AND NOT FES_WEB_DEMO_DIR)
  add_dependencies(fes_web_demos fes_cart_nes_suite super_fes_bros_package)
endif()

add_executable(fes_web_host main.cpp idb_storage.cpp)
set_target_properties(fes_web_host PROPERTIES OUTPUT_NAME fes SUFFIX .html)
target_compile_definitions(fes_web_host PRIVATE FES_HOST_VERSION="${PROJECT_VERSION}")
target_link_libraries(fes_web_host PRIVATE fes_host_common)
fes_host_target(fes_web_host)
add_dependencies(fes_web_host fes_web_demos)

set(page_files "${CMAKE_CURRENT_SOURCE_DIR}/page.js" "${CMAKE_CURRENT_SOURCE_DIR}/shell.html")
set_target_properties(fes_web_host PROPERTIES LINK_DEPENDS "${page_files};${demos}")
target_link_options(
  fes_web_host
  PRIVATE
    -sENVIRONMENT=web
    -sALLOW_MEMORY_GROWTH=1
    -sSTACK_SIZE=1MB # The default of 64 KiB is too small for ImGui and the loader of WAMR.
    "SHELL:--js-library \"${CMAKE_CURRENT_SOURCE_DIR}/page.js\""
    "SHELL:--shell-file \"${CMAKE_CURRENT_SOURCE_DIR}/shell.html\""
)
if(demos)
  target_link_options(fes_web_host PRIVATE "SHELL:--embed-file \"${demo_dir}@/demos\"")
endif()

# Provide index.html alongside fes.html so static hosts (such as GitHub Pages) serve the app at /.
add_custom_command(
  TARGET fes_web_host
  POST_BUILD
  COMMAND
    "${CMAKE_COMMAND}" -E copy_if_different
    "$<TARGET_FILE_DIR:fes_web_host>/fes.html"
    "$<TARGET_FILE_DIR:fes_web_host>/index.html"
  COMMENT "Generating index.html for static web hosting"
  VERBATIM
)
