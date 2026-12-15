# Engine modules for the Linux build.
#
# Source lists come from cmake/sources/<Module>.cmake (generated from the
# .vcproj files by tools/gen_module_lists.py). Linux-specific exclusions and
# replacements are made here, each with the reason.
#
# Each module is built as a shared object named the way the engine's LINUX
# code loads it (lowercase, no "lib" prefix, e.g. crysystem.so) and placed
# next to the executable.

option(FARCRY_LEGACY_WARNINGS "Show compiler warnings for the original engine code" OFF)

# Shared compile settings for all original engine code.
add_library(farcry_engine_flags INTERFACE)
target_include_directories(farcry_engine_flags INTERFACE ${FARCRY_CRYCOMMON})
target_compile_definitions(farcry_engine_flags INTERFACE ${FARCRY_ENGINE_DEFINES})
target_compile_options(farcry_engine_flags INTERFACE
  # C++14: the code predates C++11 and uses 'register' and std::auto_ptr,
  # both removed in C++17.
  $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++14>
  $<$<COMPILE_LANGUAGE:C>:-std=gnu99>
  # MSVC-era code: anonymous structs in unions, implicit conversions that
  # MSVC 7.1 accepted. -fpermissive turns those errors into warnings; the
  # goal is to remove it module by module.
  -fms-extensions
  $<$<COMPILE_LANGUAGE:CXX>:-fpermissive>
  # The engine type-puns floats/ints and pointers freely, and some code
  # compares 'this' with NULL. Keep the optimiser from exploiting either.
  -fno-strict-aliasing
  -fno-delete-null-pointer-checks
  -fwrapv
  # Several classes (STexPic, CTexMan, CRenderer, ...) have an operator new
  # that zero-fills the memory, and constructors that rely on it instead of
  # initialising their members. GCC may remove that zero-fill as dead before
  # the constructor runs (lifetime dead-store elimination); GCC 16 does, and
  # the client then crashed on the first texture. Keep the stores.
  $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CXX_COMPILER_ID:GNU>>:-fno-lifetime-dse>
  $<$<NOT:$<BOOL:${FARCRY_LEGACY_WARNINGS}>>:-w>
  # Stand-ins for MSVC-only headers (<io.h>, <direct.h>), searched last.
  -idirafter ${CMAKE_CURRENT_SOURCE_DIR}/compat/include
)
# Every module links the Win32 emulation. -Bsymbolic makes a module's calls to
# its own functions bind inside the module: the engine loads modules with
# RTLD_GLOBAL and several modules define functions with the same names.
target_link_libraries(farcry_engine_flags INTERFACE farcry_winbase)
target_link_options(farcry_engine_flags INTERFACE -Wl,-Bsymbolic)

# farcry_add_module(<Module> [EXCLUDE file...] [EXTRA_SOURCES file...]
#                   [INCLUDES dir...] [DEFINES def...] [LIBS lib...])
function(farcry_add_module module)
  cmake_parse_arguments(ARG "" "" "EXCLUDE;EXTRA_SOURCES;INCLUDES;DEFINES;LIBS" ${ARGN})
  include(${CMAKE_CURRENT_LIST_DIR}/sources/${module}.cmake)
  set(srcs ${${module}_SOURCES})
  foreach(ex IN LISTS ARG_EXCLUDE)
    list(FILTER srcs EXCLUDE REGEX "/${ex}$")
  endforeach()
  list(APPEND srcs ${ARG_EXTRA_SOURCES})
  string(TOLOWER ${module} out)
  add_library(${module} MODULE ${srcs})
  set_target_properties(${module} PROPERTIES PREFIX "" OUTPUT_NAME ${out} SUFFIX ".so"
                        POSITION_INDEPENDENT_CODE ON)
  target_include_directories(${module} PRIVATE ${${module}_INCLUDES} ${ARG_INCLUDES})
  target_compile_definitions(${module} PRIVATE ${${module}_DEFINES} ${ARG_DEFINES})
  target_link_libraries(${module} PRIVATE farcry_engine_flags ${ARG_LIBS})
endfunction()

# Modules are added below as they are brought up on Linux.
include(${CMAKE_CURRENT_LIST_DIR}/Modules.cmake)
