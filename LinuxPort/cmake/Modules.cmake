# Per-module Linux settings. Each EXCLUDE says why the file is not built.

farcry_add_module(CryScriptSystem)

farcry_add_module(CrySystem
  EXCLUDE
    # Win32 GUI Lua debugger (Rich Edit, common controls); not used on Linux.
    LuaDebugger/LUADBG.cpp LuaDebugger/FileTree.cpp LuaDebugger/LuaDbgInterface.cpp
  INCLUDES ${FARCRY_SOURCE_ROOT}/CrySystem/zlib
)

farcry_add_module(CryPhysics)
farcry_add_module(CryEntitySystem)
farcry_add_module(CryAnimation)
farcry_add_module(Cry3DEngine)
farcry_add_module(CryMovie)
farcry_add_module(CryFont)
farcry_add_module(CryNetwork)
# CryGame, with the Bink video functions its video panel uses implemented on
# FFmpeg (LinuxPort/src/bink/).
find_package(PkgConfig REQUIRED)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavformat libavcodec libswscale libswresample libavutil)
farcry_add_module(CryGame
  EXTRA_SOURCES ${CMAKE_CURRENT_LIST_DIR}/../src/bink/bink_ffmpeg.cpp
  INCLUDES ${CMAKE_CURRENT_LIST_DIR}/../src/bink
  LIBS PkgConfig::FFMPEG SDL2::SDL2)
farcry_add_module(XRenderNULL
  # The renderer's shared code (RenderPCH.h, Common/) lives one level up.
  INCLUDES ${FARCRY_SOURCE_ROOT}/RenderDll ${FARCRY_SOURCE_ROOT}/RenderDll/Common
)

# Input: CryInput's own code, with DirectInput 8 provided on SDL2
# (compat/include/dinput.h, src/input_sdl/dinput_sdl.cpp).
find_package(SDL2 REQUIRED)
farcry_add_module(CryInput
  EXCLUDE
    # Win32 multimedia joystick API (joyGetPosEx); gamepads will use SDL.
    Joystick.cpp
  EXTRA_SOURCES
    ${CMAKE_CURRENT_LIST_DIR}/../src/input_sdl/dinput_sdl.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../src/input_sdl/joystick_none.cpp
  LIBS SDL2::SDL2
)

# Sound: Crytek's CrySoundSystem with our own "crysound" library (the FMOD 3
# API it linked, implemented as a software mixer on SDL2 audio; see
# LinuxPort/src/crysound/). FARCRY_SILENT_SOUND builds the silent stand-in
# (src/null_sound/) under the same name instead.
option(FARCRY_SILENT_SOUND "Build the silent stand-in sound module instead of CrySoundSystem" OFF)
if(NOT FARCRY_SILENT_SOUND)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(VORBISFILE REQUIRED IMPORTED_TARGET vorbisfile)
  farcry_add_module(CrySoundSystem
    EXTRA_SOURCES ${CMAKE_CURRENT_LIST_DIR}/../src/crysound/crysound.cpp
    LIBS SDL2::SDL2 PkgConfig::VORBISFILE)
endif()

# Dedicated server: Crytek's Linux main() in FarCry_WinSV/FarCry_WinSV.cpp.
# Install layout: <game folder>/bin64linux/farcry_server plus the modules.
add_executable(farcry_server
  ${FARCRY_SOURCE_ROOT}/FarCry_WinSV/FarCry_WinSV.cpp
  ${FARCRY_SOURCE_ROOT}/FarCry_WinSV/DedicatedServer.cpp
  ${FARCRY_SOURCE_ROOT}/FarCry_WinSV/BasicConsole.cpp
  ${FARCRY_SOURCE_ROOT}/FarCry_WinSV/stdafx.cpp)
target_include_directories(farcry_server PRIVATE ${FARCRY_SOURCE_ROOT}/FarCry_WinSV)
target_link_libraries(farcry_server PRIVATE farcry_engine_flags farcry_platform)

# AI. The source release lacks 29 of CryAISystem's 50 files, including its
# core (CAISystem, AIObject, GoalOp, ...). With the complete module in the
# source tree (scripts/add-ai-source.sh adds a copy you have), the real AI is
# built; otherwise a stand-in without AI characters
# (LinuxPort/src/null_ai/NullAISystem.cpp). Both are built as cryaisystem.so.
if(EXISTS ${FARCRY_SOURCE_ROOT}/CryAISystem/CAISystem.cpp)
  file(GLOB _ai_sources ${FARCRY_SOURCE_ROOT}/CryAISystem/*.cpp)
  add_library(CryAISystem MODULE ${_ai_sources})
  set_target_properties(CryAISystem PROPERTIES PREFIX "" OUTPUT_NAME cryaisystem SUFFIX ".so"
                        POSITION_INDEPENDENT_CODE ON)
  target_include_directories(CryAISystem PRIVATE ${FARCRY_SOURCE_ROOT}/CryAISystem ${FARCRY_SOURCE_ROOT}/CryCommon)
  target_compile_definitions(CryAISystem PRIVATE CRYAISYSTEM_EXPORTS)
  target_link_libraries(CryAISystem PRIVATE farcry_engine_flags)
  message(STATUS "CryAISystem: complete source found, building the real AI")
else()
  add_library(CryAISystemNull MODULE ${CMAKE_CURRENT_LIST_DIR}/../src/null_ai/NullAISystem.cpp)
  set_target_properties(CryAISystemNull PROPERTIES PREFIX "" OUTPUT_NAME cryaisystem SUFFIX ".so"
                        POSITION_INDEPENDENT_CODE ON)
  target_link_libraries(CryAISystemNull PRIVATE farcry_engine_flags)
  message(STATUS "CryAISystem: core source missing, building the stand-in without AI characters")
endif()

# Silent stand-in for CrySoundSystem; see
# LinuxPort/src/null_sound/NullSoundSystem.cpp. Built as crysoundsystem.so
# with FARCRY_SILENT_SOUND.
if(FARCRY_SILENT_SOUND)
add_library(CrySoundSystemNull MODULE ${CMAKE_CURRENT_LIST_DIR}/../src/null_sound/NullSoundSystem.cpp)
set_target_properties(CrySoundSystemNull PROPERTIES PREFIX "" OUTPUT_NAME crysoundsystem SUFFIX ".so"
                      POSITION_INDEPENDENT_CODE ON)
target_link_libraries(CrySoundSystemNull PRIVATE farcry_engine_flags)
endif()

# Game client launcher (replaces FARCRY/Main.cpp's WinMain on Linux).
# Install layout: <game folder>/bin64linux/farcry plus the modules.
add_executable(farcry ${CMAKE_CURRENT_LIST_DIR}/../src/launcher/main.cpp)
target_link_libraries(farcry PRIVATE farcry_engine_flags)

# Vulkan renderer: the NULL renderer's sources plus src/render_vk, built with
# XRENDERVK so the module constructor makes a CVKRenderer. Output xrendervk.so
# (CrySystem opens it for every r_Driver except NULL).
find_package(Vulkan REQUIRED)
find_package(ZLIB REQUIRED)
find_program(GLSLANG_VALIDATOR NAMES glslangValidator glslang REQUIRED)
set(VK_SHADER_DIR ${CMAKE_CURRENT_LIST_DIR}/../src/render_vk/shaders)
set(VK_SHADER_OUT ${CMAKE_CURRENT_BINARY_DIR}/render_vk_shaders)
file(MAKE_DIRECTORY ${VK_SHADER_OUT})
set(VK_SHADER_HEADERS)
foreach(shader ui.vert ui.frag mesh.vert mesh.frag post.vert aa.frag)
  string(REPLACE "." "_" var ${shader})
  add_custom_command(
    OUTPUT ${VK_SHADER_OUT}/${var}.h
    COMMAND ${GLSLANG_VALIDATOR} -V --vn ${var}_spv -o ${VK_SHADER_OUT}/${var}.h ${VK_SHADER_DIR}/${shader}
    DEPENDS ${VK_SHADER_DIR}/${shader} ${VK_SHADER_DIR}/mesh_common.glsl
    COMMENT "Compiling shader ${shader}")
  list(APPEND VK_SHADER_HEADERS ${VK_SHADER_OUT}/${var}.h)
endforeach()

include(${CMAKE_CURRENT_LIST_DIR}/sources/XRenderNULL.cmake)
add_library(XRenderVK MODULE
  ${XRenderNULL_SOURCES}
  ${CMAKE_CURRENT_LIST_DIR}/../src/render_vk/vk_renderer.cpp
  ${CMAKE_CURRENT_LIST_DIR}/../src/render_vk/vk_draw.cpp
  ${CMAKE_CURRENT_LIST_DIR}/../src/render_vk/vk_textures.cpp
  ${CMAKE_CURRENT_LIST_DIR}/../src/render_vk/vk_world.cpp
  ${CMAKE_CURRENT_LIST_DIR}/../src/common/fc_testaids.cpp
  ${VK_SHADER_HEADERS})
set_target_properties(XRenderVK PROPERTIES PREFIX "" OUTPUT_NAME xrendervk SUFFIX ".so"
                      POSITION_INDEPENDENT_CODE ON)
target_include_directories(XRenderVK PRIVATE ${XRenderNULL_INCLUDES}
  ${FARCRY_SOURCE_ROOT}/RenderDll ${FARCRY_SOURCE_ROOT}/RenderDll/Common
  ${FARCRY_SOURCE_ROOT}/RenderDll/XRenderNULL ${VK_SHADER_OUT}
  ${CMAKE_CURRENT_LIST_DIR}/../src/common)
target_compile_definitions(XRenderVK PRIVATE ${XRenderNULL_DEFINES} XRENDERVK)
target_link_libraries(XRenderVK PRIVATE farcry_engine_flags SDL2::SDL2 Vulkan::Vulkan ZLIB::ZLIB)

# Crytek's Direct3D 9 renderer, running on DXVK Native (D3D9 on Vulkan) with
# vkd3d-shader compiling the game's shaders. Output xrenderd3d9.so.
option(FARCRY_BUILD_D3D9_RENDERER "Build the D3D9 renderer on DXVK Native" ON)
if(FARCRY_BUILD_D3D9_RENDERER)
  find_package(PkgConfig REQUIRED)
  # DXVK from scripts/build-dxvk.sh (or a distribution package found by pkg-config).
  set(FARCRY_DXVK_PREFIX "" CACHE PATH "Where scripts/build-dxvk.sh installed DXVK")
  if(FARCRY_DXVK_PREFIX)
    set(ENV{PKG_CONFIG_PATH} "${FARCRY_DXVK_PREFIX}/lib/pkgconfig:${FARCRY_DXVK_PREFIX}/lib/x86_64-linux-gnu/pkgconfig:$ENV{PKG_CONFIG_PATH}")
  endif()
  pkg_check_modules(DXVK_D3D9 IMPORTED_TARGET dxvk-d3d9)
  pkg_check_modules(VKD3D_SHADER IMPORTED_TARGET libvkd3d-shader>=2.1)
  if(NOT DXVK_D3D9_FOUND OR NOT VKD3D_SHADER_FOUND)
    message(FATAL_ERROR
      "The 3D renderer needs DXVK Native (D3D9) and vkd3d-shader 2.1 or newer.\n"
      "  vkd3d:  sudo pacman -S vkd3d   (Arch/CachyOS)\n"
      "  DXVK:   scripts/build-dxvk.sh deps/dxvk, then configure with -DFARCRY_DXVK_PREFIX=<that folder>\n"
      "Or build without it: -DFARCRY_BUILD_D3D9_RENDERER=OFF (menus only, no 3D).")
  endif()
  include(${CMAKE_CURRENT_LIST_DIR}/sources/XRenderD3D9.cmake)
  set(XRenderD3D9_EXCLUDE)
  list(REMOVE_ITEM XRenderD3D9_DEFINES OS_WIN32)
  set(D3D9_SOURCES)
  foreach(src ${XRenderD3D9_SOURCES})
    get_filename_component(name ${src} NAME)
    if(NOT name IN_LIST XRenderD3D9_EXCLUDE)
      list(APPEND D3D9_SOURCES ${src})
    endif()
  endforeach()
  # The libjpeg 6 decoder in the tree (as the Windows x64 build used).
  file(GLOB D3D9_JPEG6_SOURCES ${FARCRY_SOURCE_ROOT}/RenderDll/Common/Textures/Image/jpeg6/*.cpp)
  add_library(XRenderD3D9 MODULE ${D3D9_SOURCES} ${D3D9_JPEG6_SOURCES}
    ${CMAKE_CURRENT_LIST_DIR}/../src/d3dx9/d3dx9_math.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../src/d3dx9/d3dx9_tex.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../src/d3dx9/d3dx9_mesh.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../src/d3dx9/shader_compile.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../src/d3dx9/d3d9_asm.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../src/d3dx9/cg_runtime.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../src/d3dx9/user32_sdl.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../src/common/fc_testaids.cpp)
  set_target_properties(XRenderD3D9 PROPERTIES PREFIX "" OUTPUT_NAME xrenderd3d9 SUFFIX ".so"
                        POSITION_INDEPENDENT_CODE ON)
  # The D3D9 shim must come before the engine's and DXVK's headers; DXVK's own
  # windows_base.h is never used (DXVK's include dir is searched last).
  target_include_directories(XRenderD3D9 BEFORE PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../compat/d3d9)
  target_include_directories(XRenderD3D9 PRIVATE ${XRenderD3D9_DIR} ${XRenderD3D9_DIR}/CG
                             ${CMAKE_CURRENT_LIST_DIR}/../src/common
    ${FARCRY_SOURCE_ROOT}/RenderDll ${FARCRY_SOURCE_ROOT}/RenderDll/Common)
  # -fno-operator-names: the code uses "or" as a variable name (MSVC allows it).
  target_compile_options(XRenderD3D9 PRIVATE "SHELL:-idirafter ${DXVK_D3D9_INCLUDEDIR}/dxvk" -fno-operator-names)
  target_compile_definitions(XRenderD3D9 PRIVATE ${XRenderD3D9_DEFINES})
  # Ship DXVK next to the game (the modules look in their own folder first).
  find_library(FARCRY_DXVK_D3D9_LIB NAMES dxvk_d3d9 HINTS ${DXVK_D3D9_LIBRARY_DIRS} NO_DEFAULT_PATH)
  if(FARCRY_DXVK_D3D9_LIB)
    get_filename_component(_dxvk_real "${FARCRY_DXVK_D3D9_LIB}" REALPATH)
    add_custom_command(TARGET XRenderD3D9 POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy "${_dxvk_real}" "$<TARGET_FILE_DIR:XRenderD3D9>/libdxvk_d3d9.so.0"
      COMMENT "Copying DXVK next to the game")
  endif()
  target_link_libraries(XRenderD3D9 PRIVATE farcry_engine_flags SDL2::SDL2 ZLIB::ZLIB
                        PkgConfig::DXVK_D3D9 PkgConfig::VKD3D_SHADER)
endif()
