# Copies the built game files (not the tests) from FROM to TO; see FARCRY_GAME_DIR.
file(MAKE_DIRECTORY "${TO}")
file(GLOB _files "${FROM}/*.so" "${FROM}/*.so.*" "${FROM}/farcry" "${FROM}/farcry_server")
set(_n 0)
foreach(f ${_files})
  get_filename_component(name "${f}" NAME)
  if(name STREQUAL "fcprobe.so")   # test library
    continue()
  endif()
  execute_process(COMMAND ${CMAKE_COMMAND} -E copy_if_different "${f}" "${TO}/${name}"
                  RESULT_VARIABLE r)
  if(NOT r EQUAL 0)
    message(FATAL_ERROR "Could not copy ${name} to ${TO}")
  endif()
  math(EXPR _n "${_n} + 1")
endforeach()
message(STATUS "${_n} game files are up to date in ${TO}")
