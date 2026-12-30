# Builds C cartridges for wasm32-unknown-unknown with sdk/c/fes.h.
#
# The compiler and linker come from the FES_WASM_CLANG / FES_WASM_LD cache or environment variables
# (set by the Nix devShell), or from PATH. FES_WASM_TOOLCHAIN_FOUND reports whether both exist.

if(NOT FES_WASM_CLANG AND DEFINED ENV{FES_WASM_CLANG})
  set(FES_WASM_CLANG "$ENV{FES_WASM_CLANG}" CACHE FILEPATH "clang with a wasm32 backend")
endif()
if(NOT FES_WASM_LD AND DEFINED ENV{FES_WASM_LD})
  set(FES_WASM_LD "$ENV{FES_WASM_LD}" CACHE FILEPATH "wasm-ld linker")
endif()
# Emscripten comes with both programs, but does not put them on the PATH.
set(fes_wasm_hints)
if(EMSCRIPTEN)
  find_program(FES_EM_CONFIG NAMES em-config HINTS "${EMSCRIPTEN_ROOT_PATH}")
  mark_as_advanced(FES_EM_CONFIG)
  if(FES_EM_CONFIG)
    execute_process(
      COMMAND "${FES_EM_CONFIG}" LLVM_ROOT
      OUTPUT_VARIABLE fes_wasm_hints
      OUTPUT_STRIP_TRAILING_WHITESPACE
      ERROR_QUIET
    )
  endif()
endif()
find_program(FES_WASM_CLANG NAMES clang HINTS ${fes_wasm_hints} DOC "clang with a wasm32 backend")
find_program(FES_WASM_LD NAMES wasm-ld HINTS ${fes_wasm_hints} DOC "wasm-ld linker")

set(FES_WASM_TOOLCHAIN_FOUND FALSE)
if(FES_WASM_CLANG AND FES_WASM_LD)
  execute_process(
    COMMAND "${FES_WASM_CLANG}" --print-targets
    OUTPUT_VARIABLE fes_wasm_targets
    ERROR_QUIET
  )
  if(fes_wasm_targets MATCHES "wasm32")
    set(FES_WASM_TOOLCHAIN_FOUND TRUE)
  endif()
endif()
if(FES_WASM_TOOLCHAIN_FOUND)
  message(STATUS "FES: wasm32 toolchain: ${FES_WASM_CLANG} + ${FES_WASM_LD}")
else()
  message(WARNING "FES: no wasm32 toolchain (FES_WASM_CLANG / FES_WASM_LD); C cartridges and their tests are skipped")
endif()

set(FES_SDK_C_DIR "${CMAKE_CURRENT_LIST_DIR}/../sdk/c")

# fes_add_cart(<name> <source>...) creates target <name>, which builds <name>.wasm in the current
# binary directory. The path is stored in the target property FES_CART_FILE.
#
# Each source is compiled on its own, because the compiler writes one dependency file per source.
# With these, changing any header (the SDK's or the cartridge's own) or #embed file rebuilds the
# cartridge. All generators that this project uses support DEPFILE: Ninja and Makefiles.
function(fes_add_cart name)
  set(output "${CMAKE_CURRENT_BINARY_DIR}/${name}.wasm")
  set(object_dir "${CMAKE_CURRENT_BINARY_DIR}/${name}.dir")
  file(MAKE_DIRECTORY "${object_dir}")
  set(objects)
  foreach(source IN LISTS ARGN)
    get_filename_component(source "${source}" ABSOLUTE)
    get_filename_component(source_name "${source}" NAME)
    list(LENGTH objects index) # Sources in different directories may have the same name.
    set(object "${object_dir}/${index}_${source_name}.o")
    list(APPEND objects "${object}")
    add_custom_command(
      OUTPUT "${object}"
      COMMAND
        "${FES_WASM_CLANG}" --target=wasm32-unknown-unknown -std=c11 -O2 -ffreestanding
        -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror
        -mbulk-memory "-I${FES_SDK_C_DIR}"
        -MMD -MF "${object}.d" -MT "${object}"
        -c "${source}" -o "${object}"
      DEPENDS "${source}"
      DEPFILE "${object}.d"
      COMMENT "Compiling ${source_name} for cartridge ${name}"
      VERBATIM
    )
  endforeach()
  add_custom_command(
    OUTPUT "${output}"
    COMMAND
      "${FES_WASM_CLANG}" --target=wasm32-unknown-unknown -nostdlib "-fuse-ld=${FES_WASM_LD}"
      -Wl,--no-entry -Wl,--export-memory -Wl,-z,stack-size=16384
      -o "${output}" ${objects}
    DEPENDS ${objects}
    COMMENT "Building cartridge ${name}.wasm"
    VERBATIM
  )
  add_custom_target(${name} ALL DEPENDS "${output}")
  set_target_properties(${name} PROPERTIES FES_CART_FILE "${output}")
endfunction()
