# WAMR (wasm-micro-runtime), built from pinned sources as the external target `fes_wamr`.
#
# WAMR's build scripts set directory-wide flags, definitions, and include paths. Keeping them in this
# directory isolates them from libfes, whose own code is compiled with -Werror.

if(FES_WAMR_SOURCE_DIR)
  message(STATUS "FES: using local WAMR source tree at ${FES_WAMR_SOURCE_DIR}")
  set(WAMR_ROOT_DIR "${FES_WAMR_SOURCE_DIR}")
else()
  include(FetchContent)
  # SOURCE_SUBDIR names a directory without a CMakeLists.txt: only the sources are wanted here.
  FetchContent_Declare(
    fes_wamr_src
    GIT_REPOSITORY "${FES_WAMR_GIT_REPOSITORY}"
    GIT_TAG "${FES_WAMR_GIT_TAG}"
    SOURCE_SUBDIR fes-sources-only
  )
  FetchContent_MakeAvailable(fes_wamr_src)
  set(WAMR_ROOT_DIR "${fes_wamr_src_SOURCE_DIR}")
endif()

if(EMSCRIPTEN)
  # WAMR has no Emscripten platform, but its Linux one only needs the POSIX functions that Emscripten
  # provides. X86_32 stands for "32-bit, little-endian, and allows unaligned memory accesses", which is
  # true for WebAssembly. No code for x86 gets in: see WAMR_BUILD_INVOKE_NATIVE_GENERAL below.
  set(WAMR_BUILD_PLATFORM linux)
  set(WAMR_BUILD_TARGET X86_32)
  # Emscripten's own <stdio.h> declares the WASI types already, through <wasi/api.h>. This is the include
  # guard of WAMR's copy, platform_wasi_types.h.
  add_compile_definitions(_PLATFORM_WASI_TYPES_H)
elseif(NOT DEFINED WAMR_BUILD_PLATFORM)
  string(TOLOWER "${CMAKE_SYSTEM_NAME}" WAMR_BUILD_PLATFORM)
endif()

# Interpreter only: the same deterministic engine on every host.
set(WAMR_BUILD_INTERP 1)
if(FES_WAMR_FAST_INTERP)
  set(WAMR_BUILD_FAST_INTERP 1)
else()
  set(WAMR_BUILD_FAST_INTERP 0)
endif()
set(WAMR_BUILD_AOT 0)
set(WAMR_BUILD_JIT 0)
set(WAMR_BUILD_FAST_JIT 0)

# No ambient imports: cartridges can only reach the "fes" module.
set(WAMR_BUILD_LIBC_BUILTIN 0)
set(WAMR_BUILD_LIBC_WASI 0)
set(WAMR_BUILD_LIB_PTHREAD 0)
set(WAMR_BUILD_LIB_WASI_THREADS 0)
set(WAMR_BUILD_MULTI_MODULE 0)
set(WAMR_BUILD_THREAD_MGR 0)
set(WAMR_BUILD_SHARED_MEMORY 0)
set(WAMR_DISABLE_APP_ENTRY 1)

# LLVM emits the reference-types encoding of call_indirect by default.
set(WAMR_BUILD_BULK_MEMORY 1)
set(WAMR_BUILD_REF_TYPES 1)
set(WAMR_BUILD_SIMD 0)
set(WAMR_BUILD_TAIL_CALL 0)
set(WAMR_BUILD_MINI_LOADER 0)

# Keep the linear memory exactly as the cartridge declares it.
set(WAMR_BUILD_SHRUNK_MEMORY 0)
# Deterministic infinite-loop guard.
set(WAMR_BUILD_INSTRUCTION_METERING 1)
# Software bounds checks: no process-wide signal handlers and no 8 GiB mappings.
set(WAMR_DISABLE_HW_BOUND_CHECK 1)
# Lets fes_wamr_shim.c own (and restore) the linear memory.
set(WAMR_BUILD_ALLOC_WITH_USAGE 1)
# libfes only registers "raw" natives, so the per-ABI assembly trampolines are not needed.
set(WAMR_BUILD_INVOKE_NATIVE_GENERAL 1)

include("${WAMR_ROOT_DIR}/build-scripts/runtime_lib.cmake")

add_library(fes_wamr_runtime STATIC ${WAMR_RUNTIME_LIB_SOURCE})
set_target_properties(fes_wamr_runtime PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(NOT MSVC)
  # External code: no warnings. The interpreter relies on unaligned loads and similar constructs, so
  # UBSan is off here; ASan stays on. Optimizing it keeps Debug builds usable.
  target_compile_options(
    fes_wamr_runtime
    PRIVATE -w -fno-sanitize=undefined $<$<CONFIG:Debug>:-O1>
  )
endif()
find_package(Threads REQUIRED)
target_link_libraries(fes_wamr_runtime PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
if(UNIX)
  target_link_libraries(fes_wamr_runtime PUBLIC m)
endif()

# The shim is FES code that needs WAMR's internal structures, and therefore exactly the definitions
# WAMR itself was compiled with. It sees WAMR's headers as system headers.
get_directory_property(fes_wamr_include_dirs INCLUDE_DIRECTORIES)
add_library(fes_wamr_shim OBJECT fes_wamr_shim.c)
set_target_properties(
  fes_wamr_shim
  PROPERTIES
    INCLUDE_DIRECTORIES ""
    POSITION_INDEPENDENT_CODE ON
)
target_include_directories(fes_wamr_shim SYSTEM PRIVATE ${fes_wamr_include_dirs})
target_include_directories(fes_wamr_shim PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
fes_target_warnings(fes_wamr_shim)
set_target_properties(fes_wamr_shim PROPERTIES C_EXTENSIONS ON)

add_library(fes_wamr INTERFACE)
target_sources(fes_wamr INTERFACE $<TARGET_OBJECTS:fes_wamr_shim>)
target_include_directories(
  fes_wamr
  SYSTEM INTERFACE "${WAMR_ROOT_DIR}/core/iwasm/include"
)
target_include_directories(fes_wamr INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(fes_wamr INTERFACE fes_wamr_runtime)
