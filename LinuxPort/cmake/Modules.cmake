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

# Client-only modules. A dedicated server (and the first milestone, a level
# running headless with the NULL renderer) does not load them. Both need new
# backends before they can build: CryInput is DirectInput 8 (to be replaced by
# SDL2) and CrySoundSystem links Crytek's closed, Windows-only crysound
# library (FMOD 3), to be replaced by OpenAL.
option(FARCRY_BUILD_CLIENT_MODULES "Build CryInput and CrySoundSystem (not yet ported)" OFF)
if(FARCRY_BUILD_CLIENT_MODULES)
  farcry_add_module(CrySoundSystem INCLUDES ${FARCRY_SOURCE_ROOT}/CrySoundSystem/OggVorbisInclude)
  farcry_add_module(CryInput)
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
