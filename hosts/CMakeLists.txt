# C++20 hosts. They only use the public C11 API of libfes (core/include/fes/*.h).

if(FES_BUILD_WEB_HOST)
  include("${CMAKE_CURRENT_SOURCE_DIR}/web/sdl3.cmake")
else()
  find_package(SDL3 CONFIG REQUIRED)
endif()

# fes_host_target(<target>): C++20 without extensions, and the warnings of FES's own code.
function(fes_host_target target)
  set_target_properties(
    ${target}
    PROPERTIES
      CXX_STANDARD 20
      CXX_STANDARD_REQUIRED ON
      CXX_EXTENSIONS OFF
  )
  fes_target_warnings(${target})
endfunction()

add_subdirectory(imgui)
add_subdirectory(common)
if(FES_BUILD_SDL3_HOST)
  add_subdirectory(sdl3)
endif()
