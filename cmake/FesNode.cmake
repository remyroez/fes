# fes_node_programs(): with Emscripten, the programs of the current directory run in Node.js and see the
# files of this computer. Then fes-pack can work during the build, and tests can run in ctest. Without
# Emscripten, it does nothing.
macro(fes_node_programs)
  if(EMSCRIPTEN)
    add_link_options(
      -sENVIRONMENT=node -sNODERAWFS=1 -sEXIT_RUNTIME=1 -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1MB
    )
  endif()
endmacro()
