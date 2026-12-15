# Far Cry 1 — Linux port

Native 64-bit Linux build of the Far Cry 1 engine from this source release.
**Not playable yet.** The dedicated server runs on Linux: it loads the
multiplayer level `mp_cliffside` from the retail game data and keeps running
it headless (NULL renderer, no AI characters). The game client starts, opens
a window and draws its 2D layer (menus, console, fonts, textures) through the
new Vulkan renderer, with keyboard and mouse through SDL2. The 3D world,
sound and video are next (see the roadmap below).

## Build

Requirements: Linux x86-64, CMake 3.20+, GCC 9+ (tested with GCC 13),
SDL2, the Vulkan headers and loader, glslang (shader compiler) and zlib.

```sh
sudo pacman -S cmake gcc sdl2 vulkan-headers vulkan-icd-loader glslang zlib   # Arch, CachyOS
sudo apt install cmake g++ libsdl2-dev libvulkan-dev glslang-tools zlib1g-dev # Debian, Ubuntu
```

Running the client also needs a Vulkan 1.3 driver (Mesa or NVIDIA's; any GPU
from roughly 2016 on).

```sh
cmake -S LinuxPort -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 6
ctest --test-dir build --output-on-failure
LinuxPort/tools/check_symbols.sh build/bin     # every module's imports are satisfied
```

Keep the number of parallel jobs to about one per 5 GB of RAM: a few of the
engine files need over 2 GB each to compile, and `--parallel` without a
number starts one compiler per CPU core, which can run a large machine out
of memory.

Everything lands in `build/bin/`: the engine modules (`crysystem.so`,
`cryphysics.so`, …, lowercase, as the engine's Linux code loads them),
`libfarcry_winbase.so`, the Vulkan renderer `xrendervk.so`, the `farcry`
client and `farcry_server` executables, and the tests.

Options:

| Option | Default | |
|---|---|---|
| `FARCRY_BUILD_ENGINE` | ON | Engine modules and server. OFF builds only the platform libraries and tests. |
| `FARCRY_BUILD_CLIENT_MODULES` | OFF | CrySoundSystem. It does not build yet (closed FMOD-based library); the client runs silent. |
| `FARCRY_LEGACY_WARNINGS` | OFF | Show compiler warnings for the original engine code (thousands). |

## Running the dedicated server

The server expects the layout Crytek's Linux server used: the game folder
(with `FCData/`, `Levels/`, `Scripts/` … from a legally owned installation)
contains a `bin64linux/` folder with `farcry_server` and the `.so` modules.

```sh
mkdir -p /path/to/FarCry/bin64linux
cp build/bin/*.so build/bin/farcry_server /path/to/FarCry/bin64linux/
/path/to/FarCry/bin64linux/farcry_server
```

It can be started from any working directory; it changes to the game folder
itself. Game files are found regardless of letter case. At its `>` prompt,
start a map by choosing a game type the map supports, then the map:

```
g_gametype FFA
start_server mp_cliffside
```

`g_gametype` must match one of the map's missions (`mp_cliffside` has FFA and
TDM); otherwise the server reports that the mission was not found. `quit`
stops it.

The server needs these files from a retail installation: `FCData/Scripts.pak`,
`Objects*.pak`, `Shaders.pak`, `effects.pak`, `CCGF_CACHE.PAK`,
`Textures1.pak`, `Textures2.pak` and the level folder. It does not use music,
sounds or the large texture pak.

## Running the game client

Same layout as the server: copy everything into `bin64linux/` inside the
game folder and start `farcry`.

```sh
cp build/bin/*.so build/bin/farcry /path/to/FarCry/bin64linux/
/path/to/FarCry/bin64linux/farcry
```

It reads the resolution from the game's `system.cfg` (`r_Width`,
`r_Height`). While the port is in development it always starts in a window:
a crash in fullscreen can leave the desktop black. To allow fullscreen
(`r_Fullscreen = "1"`), also set `FC_FULLSCREEN=1`; it then uses the desktop
resolution. Any `r_Driver` setting other than `NULL` selects the Vulkan
renderer. The client needs the whole installation, including
`FCData/Textures.pak` and `Languages/` (fonts and menu text).

What works at this stage: the main menu with its text and images, the
console, mouse and keyboard. A level does not render yet (the 3D renderer is
the next step), and there is no sound.

For testing, these environment variables are read by the renderer:

| Variable | |
|---|---|
| `FC_VK_VALIDATION=1` | Enable the Vulkan validation layer; messages go to `log.txt` and the terminal. |
| `FC_SCREENSHOT_FRAMES=60,300` | Save those frames as PNG files. |
| `FC_SCREENSHOT_DIR=dir` | Where to save them (default: the game folder). |
| `FC_QUIT_AFTER_FRAMES=n` | Quit after `n` frames. |
| `FC_FULLSCREEN=1` | Allow fullscreen when `r_Fullscreen` is set. |
| `FC_VK_DEVICE=i` | Use the `i`th Vulkan device instead of the first discrete GPU. |
| `FC_VK_TEST_TEXTURE=path` | Draw that game texture over the menu (checks the texture loader). |

## Module status

| Module | Builds | Notes |
|---|---|---|
| CrySystem | yes | HTTP downloads always fail (WinInet stand-in); Lua debugger GUI excluded |
| CryScriptSystem (Lua) | yes | |
| CryPhysics | yes | |
| CryEntitySystem | yes | |
| CryAnimation | yes | |
| Cry3DEngine | yes | |
| CryMovie | yes | |
| CryFont | yes | |
| CryNetwork | yes | Ubi.com (`NOT_USE_UBICOM_SDK`) and PunkBuster disabled |
| CryGame | yes | |
| XRenderNULL | yes | No JPEG export in 64-bit builds (as on Windows x64) |
| XRenderVK | yes, 2D | New Vulkan renderer (`src/render_vk/`): window, textures, menus, fonts; 3D world next |
| CryInput | yes | DirectInput 8 provided on SDL2 (`src/input_sdl/`); no gamepad yet |
| farcry | yes | Client launcher (`src/launcher/`), replaces `FARCRY/Main.cpp`'s `WinMain` |
| farcry_server | yes | Crytek's Linux dedicated-server `main()` |
| CryAISystem | stand-in | 13 of its 21 source files are missing; a no-op AI module is built instead (see below) |
| CrySoundSystem | no | Links Crytek's closed `crysound` (FMOD 3) library; needs an OpenAL backend |
| XRenderD3D9, XRenderOGL | not built | Windows renderers; used as the reference for the Vulkan renderer |

"Builds" means it compiles and links, and `check_symbols.sh` finds no
unresolved imports. Tested at run time with the Steam release of the game:
the dedicated server loading `mp_cliffside` (FFA), and the client reaching
the main menu (Mesa llvmpipe, Vulkan validation layer clean).

### Missing AI source

`CryAISystem.vcproj` lists 21 files; only 8 are in this release. The core —
`CAISystem.cpp`, `AIObject.cpp`, `GoalOp.cpp`, `GoalPipe.cpp`,
`CryAISystem.cpp`, `AIPlayer.cpp`, `AIVehicle.cpp`, `Formation.cpp`,
`CTriangulator.cpp` and others — is absent, so enemy AI cannot be built from
this source. The engine and game code call the AI system in about 40 places
and mostly assume it exists, so the build includes `src/null_ai/`, a
stand-in `cryaisystem.so` that implements the AI interface with no-ops (no AI
objects, searches find nothing). That is enough for multiplayer maps, which
have no AI characters. Single-player needs the real AI.

## What is in this folder

* `CMakeLists.txt`, `cmake/` — the build. `cmake/sources/*.cmake` are
  generated from the `.vcproj` files by `tools/gen_module_lists.py`;
  `cmake/Modules.cmake` holds the Linux exclusions, each with its reason.
* `src/winbase_posix.cpp` — implementation of `CryCommon/WinBase.h`, the
  Win32 subset the engine's `LINUX` code paths include (threads, events,
  critical sections, overlapped file reads, `_findfirst`, case-insensitive
  file access, module loading …). Built as `libfarcry_winbase.so` so all
  modules share one copy of its state.
* `src/platform_posix.cpp`, `include/farcry/platform.hpp` — small modern C++
  layer (executable path, XDG data directory, cached case-insensitive path
  resolution, `SharedLibrary`).
* `compat/include/` — stand-ins for MSVC-only headers (`<io.h>`,
  `<direct.h>`, the DirectInput 8 subset in `<dinput.h>`), searched after
  the system headers.
* `src/launcher/` — the `farcry` client executable.
* `src/input_sdl/` — DirectInput 8 on SDL2 for CryInput.
* `src/render_vk/` — the Vulkan renderer (see "Renderer design" below).
* `src/null_ai/` — the stand-in AI module.
* `tests/` — `platform_tests`, `winbase_tests` and `dinput_tests`. They do not use `assert`,
  so they also check in Release builds. Both are clean under
  AddressSanitizer/UBSan and ThreadSanitizer.
* `tools/` — `gen_module_lists.py`, `fix_includes.py`, `check_symbols.sh`.
* `docs/ENGINE_CHANGES.md` — every change made to the original engine
  sources, with the reason, including bugs found in the original code.

## Known limitations of the foundation

* The engine code is compiled with `-fpermissive` and `-w`: MSVC 7.1-era code
  produces thousands of warnings. Removing `-fpermissive` module by module is
  part of the cleanup still to do.
* `ReadFileEx` reads synchronously on the calling thread (the stream engine
  already does its IO on a worker thread) and delivers the completion at the
  next alertable wait, as Windows does.
* `QueueUserAPC` only queues to the calling thread.
* Thread priorities are ignored (raising them needs privileges on Linux).

## Known limitations of the client so far

* The renderer draws the 2D layer only. Texture formats used by the 3D world
  (bump and DSDT maps, cube and 3D textures) are skipped with a warning.
* No gamma control yet (`r_Gamma`), no anti-aliasing, no anisotropic
  filtering yet.
* Text input: keys are translated with a US layout; AltGr characters and
  dead keys are not supported yet.
* No clipboard in text fields (it used the Win32 clipboard).
* Each texture has its own GPU allocation; a level's thousands of textures
  will need a sub-allocator (planned with the 3D renderer).

## Renderer design

`xrendervk.so` is built from the NULL renderer's sources plus
`src/render_vk/`. `CVKRenderer` derives from `CNULLRenderer`, which already
does the engine-side work every renderer shares (shader scripts, texture
bookkeeping, render pipeline state); the Vulkan class adds the window, the
device, real textures and drawing. Only one engine file changes for it (the
module constructor).

* Vulkan 1.3: dynamic rendering, synchronization2, a timeline semaphore for
  every submit, push descriptors. Two frames in flight.
* Textures arrive in the D3D9 layouts the engine already produces (BGRA,
  DXT1/3/5 as BC1/2/3, 8-bit alpha, …) and are uploaded through a staging
  batch submitted ahead of each frame; mipmaps missing from the file are
  generated on the GPU.
* D3D9 state (`GS_*` blend, depth, alpha test, colour masks) maps to cached
  pipelines plus dynamic state. The viewport is flipped so the engine's D3D
  matrices work unchanged.
* The 2D calls (`Draw2dImage`, fonts, dynamic vertex buffers) follow the
  D3D9 renderer's code, including its texture coordinates and colour
  packing.

## Roadmap

The aim is first a faithful port (the game running on Linux as it did on
Windows), then modernisation. Where port work would otherwise have to be
redone later, it is done the modern way now.

1. **Foundation** (done): build system, Win32 emulation, case-insensitive
   files, server entry point.
2. **Milestone 1** (done): a level loads and runs headless (NULL renderer).
3. **Parallel tracks:**
   * **Renderer:** a new Vulkan renderer, recreating the original look
     first. The D3D9 and 2004 OpenGL renderers are the reference. Done:
     window, device, textures, the 2D layer (menus, fonts, console).
     Next: the 3D world (terrain, objects, characters, shaders, water,
     shadows, effects).
   * Done: SDL2 window and input, client launcher. Still to do: OpenAL
     audio, cutscene video (Bink/DivX), gamepads.
   * AI: the missing source has to be found or the AI rebuilt for
     single-player.
   * Networking: LAN and direct-IP play. Internet play (Ubisoft's master
     servers) is dropped for now.
4. **Milestone 2:** first playable level. Then validation and packaging.
5. **Milestone 3:** fully playable on Linux.
6. **Modernisation:** widescreen and adjustable field of view, high refresh
   rates (game timing and physics decoupled from frame rate), visual upgrades
   on the new renderer, code clean-up (removing `-fpermissive`, fixing hidden
   warnings), and optionally multithreading.
