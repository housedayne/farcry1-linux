cmake_minimum_required(VERSION 3.20)
project(FarCryLinux VERSION 0.2.0 LANGUAGES C CXX)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 9)
  message(FATAL_ERROR "GCC 9 or newer is required (std::filesystem without -lstdc++fs)")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Only 64-bit builds are supported (the engine uses Crytek's LINUX64 configuration)")
endif()

option(FARCRY_BUILD_ENGINE "Build the engine modules (work in progress)" ON)
include(CTest)

# Everything (executables and engine .so modules) goes into one folder, as the
# engine loads its modules from the executable's directory.
set(FARCRY_OUTPUT_DIR ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${FARCRY_OUTPUT_DIR})
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${FARCRY_OUTPUT_DIR})

# Modules and tools find libfarcry_winbase.so in their own directory.
set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)
set(CMAKE_BUILD_RPATH "$ORIGIN")
set(CMAKE_INSTALL_RPATH "$ORIGIN")

# The Far Cry source tree (with patches/ applied). Defaults to the folder
# above LinuxPort/, i.e. LinuxPort/ placed inside the source tree; set it to
# build from a separate checkout of this repository.
set(FARCRY_SOURCE_ROOT "" CACHE PATH "Far Cry 1 source tree with the Linux patch applied")
if(NOT FARCRY_SOURCE_ROOT)
  get_filename_component(FARCRY_SOURCE_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/.. ABSOLUTE)
endif()
get_filename_component(FARCRY_SOURCE_ROOT ${FARCRY_SOURCE_ROOT} ABSOLUTE)
if(NOT EXISTS ${FARCRY_SOURCE_ROOT}/CryCommon/platform.h)
  message(FATAL_ERROR "FARCRY_SOURCE_ROOT=${FARCRY_SOURCE_ROOT} is not a Far Cry 1 source tree "
                      "(no CryCommon/platform.h). Pass -DFARCRY_SOURCE_ROOT=<path>.")
endif()
if(NOT EXISTS ${FARCRY_SOURCE_ROOT}/CryCommon/WinBase.h)
  message(FATAL_ERROR "${FARCRY_SOURCE_ROOT} has not been patched for Linux "
                      "(no CryCommon/WinBase.h). Run scripts/apply.sh on it first.")
endif()
set(FARCRY_CRYCOMMON ${FARCRY_SOURCE_ROOT}/CryCommon)

# Defines every engine translation unit is compiled with (Crytek's 64-bit
# Linux configuration; see CryCommon/ProjectDefines.h).
set(FARCRY_ENGINE_DEFINES LINUX LINUX64 _LINUX)

# ---------------------------------------------------------------------------
# farcry_platform: engine-independent primitives (modern C++)
# ---------------------------------------------------------------------------
add_library(farcry_platform STATIC src/platform_posix.cpp)
target_include_directories(farcry_platform PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(farcry_platform PUBLIC cxx_std_17)
target_compile_options(farcry_platform PRIVATE -Wall -Wextra -Wpedantic)
set_target_properties(farcry_platform PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(farcry_platform PUBLIC ${CMAKE_DL_LIBS})

# ---------------------------------------------------------------------------
# farcry_winbase: the Win32 subset declared in CryCommon/WinBase.h
# ---------------------------------------------------------------------------
# A shared library, so all engine modules share one copy of its state
# (GetLastError, find handles, per-thread IO completion queues).
find_package(Threads REQUIRED)
add_library(farcry_winbase SHARED src/winbase_posix.cpp)
set_target_properties(farcry_winbase PROPERTIES OUTPUT_NAME farcry_winbase)
target_include_directories(farcry_winbase PUBLIC ${FARCRY_CRYCOMMON})
target_compile_definitions(farcry_winbase PUBLIC ${FARCRY_ENGINE_DEFINES})
# CHandle in LinuxSpecific.h uses GNU 'typeof'; C++17 is fine for this file.
target_compile_options(farcry_winbase PRIVATE -std=gnu++17 -Wall -Wextra -Wno-ignored-qualifiers)
set_target_properties(farcry_winbase PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(farcry_winbase PUBLIC farcry_platform Threads::Threads ${CMAKE_DL_LIBS})

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(BUILD_TESTING)
  add_library(fc_probe MODULE tests/probe_library.cpp)
  set_target_properties(fc_probe PROPERTIES PREFIX "" OUTPUT_NAME fcprobe)

  add_executable(platform_tests tests/platform_tests.cpp)
  target_link_libraries(platform_tests PRIVATE farcry_platform)
  target_compile_definitions(platform_tests PRIVATE PROBE_LIBRARY="$<TARGET_FILE:fc_probe>")
  add_dependencies(platform_tests fc_probe)
  add_test(NAME platform_tests COMMAND platform_tests)

  add_executable(winbase_tests tests/winbase_tests.cpp)
  target_link_libraries(winbase_tests PRIVATE farcry_winbase)
  target_compile_definitions(winbase_tests PRIVATE PROBE_DLL_NAME="FcProbe.dll")
  target_compile_options(winbase_tests PRIVATE -std=gnu++17 -Wno-ignored-qualifiers)
  add_dependencies(winbase_tests fc_probe)
  add_test(NAME winbase_tests COMMAND winbase_tests)
endif()

if(BUILD_TESTING AND FARCRY_BUILD_ENGINE)
  find_package(SDL2 REQUIRED)
  add_executable(dinput_tests tests/dinput_tests.cpp src/input_sdl/dinput_sdl.cpp)
  target_include_directories(dinput_tests PRIVATE ${FARCRY_SOURCE_ROOT}/CryInput tests)
  target_link_libraries(dinput_tests PRIVATE farcry_engine_flags SDL2::SDL2)
  add_test(NAME dinput_tests COMMAND dinput_tests)
endif()

if(FARCRY_BUILD_ENGINE)
  include(cmake/EngineModules.cmake)
endif()

# Copy the game files into the game's bin64linux folder after every build.
# -DFARCRY_GAME_DIR=/path/to/FarCry (the folder with FCData/ and Levels/).
set(FARCRY_GAME_DIR "" CACHE PATH "Game folder: after each build, the game files are copied to its bin64linux/")
if(FARCRY_BUILD_ENGINE AND FARCRY_GAME_DIR)
  get_property(_fc_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
  set(_fc_deploy_deps)
  foreach(t ${_fc_targets})
    get_target_property(_type ${t} TYPE)
    if(_type MATCHES "MODULE_LIBRARY|SHARED_LIBRARY|EXECUTABLE")
      list(APPEND _fc_deploy_deps ${t})
    endif()
  endforeach()
  add_custom_target(deploy_to_game ALL
    COMMAND ${CMAKE_COMMAND} -DFROM=${FARCRY_OUTPUT_DIR} -DTO=${FARCRY_GAME_DIR}/bin64linux
            -P ${CMAKE_CURRENT_LIST_DIR}/cmake/Deploy.cmake
    COMMENT "Copying the game files to ${FARCRY_GAME_DIR}/bin64linux")
  add_dependencies(deploy_to_game ${_fc_deploy_deps})
endif()
