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
