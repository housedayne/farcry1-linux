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
farcry_add_module(CryGame)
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

# Sound. Needs a new backend before it can build: CrySoundSystem links
# Crytek's closed, Windows-only crysound library (FMOD 3), to be replaced by
# OpenAL. Without it the client runs silently (CrySystem skips sound on Linux).
option(FARCRY_BUILD_CLIENT_MODULES "Build CrySoundSystem (not yet ported)" OFF)
if(FARCRY_BUILD_CLIENT_MODULES)
  farcry_add_module(CrySoundSystem INCLUDES ${FARCRY_SOURCE_ROOT}/CrySoundSystem/OggVorbisInclude)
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

# Stand-in for CryAISystem, whose core source files are missing from the
# release (see LinuxPort/src/null_ai/NullAISystem.cpp). Built as cryaisystem.so
# so the engine loads it in place of the real module.
add_library(CryAISystemNull MODULE ${CMAKE_CURRENT_LIST_DIR}/../src/null_ai/NullAISystem.cpp)
set_target_properties(CryAISystemNull PROPERTIES PREFIX "" OUTPUT_NAME cryaisystem SUFFIX ".so"
                      POSITION_INDEPENDENT_CODE ON)
target_link_libraries(CryAISystemNull PRIVATE farcry_engine_flags)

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
foreach(shader ui.vert ui.frag)
  string(REPLACE "." "_" var ${shader})
  add_custom_command(
    OUTPUT ${VK_SHADER_OUT}/${var}.h
    COMMAND ${GLSLANG_VALIDATOR} -V --vn ${var}_spv -o ${VK_SHADER_OUT}/${var}.h ${VK_SHADER_DIR}/${shader}
    DEPENDS ${VK_SHADER_DIR}/${shader}
    COMMENT "Compiling shader ${shader}")
  list(APPEND VK_SHADER_HEADERS ${VK_SHADER_OUT}/${var}.h)
endforeach()

include(${CMAKE_CURRENT_LIST_DIR}/sources/XRenderNULL.cmake)
add_library(XRenderVK MODULE
  ${XRenderNULL_SOURCES}
  ${CMAKE_CURRENT_LIST_DIR}/../src/render_vk/vk_renderer.cpp
  ${CMAKE_CURRENT_LIST_DIR}/../src/render_vk/vk_draw.cpp
  ${CMAKE_CURRENT_LIST_DIR}/../src/render_vk/vk_textures.cpp
  ${VK_SHADER_HEADERS})
set_target_properties(XRenderVK PROPERTIES PREFIX "" OUTPUT_NAME xrendervk SUFFIX ".so"
                      POSITION_INDEPENDENT_CODE ON)
target_include_directories(XRenderVK PRIVATE ${XRenderNULL_INCLUDES}
  ${FARCRY_SOURCE_ROOT}/RenderDll ${FARCRY_SOURCE_ROOT}/RenderDll/Common
  ${FARCRY_SOURCE_ROOT}/RenderDll/XRenderNULL ${VK_SHADER_OUT})
target_compile_definitions(XRenderVK PRIVATE ${XRenderNULL_DEFINES} XRENDERVK)
target_link_libraries(XRenderVK PRIVATE farcry_engine_flags SDL2::SDL2 Vulkan::Vulkan ZLIB::ZLIB)
