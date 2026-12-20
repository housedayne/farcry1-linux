# Far Cry 1 — Linux port

Native 64-bit Linux build of the Far Cry 1 engine from this source release.
**Not playable yet.** The dedicated server runs on Linux: it loads the
multiplayer level `mp_cliffside` from the retail game data and keeps running
it headless (NULL renderer, no AI characters). The game client starts, opens
a window and draws its 2D layer (menus, console, fonts, textures) through the
new Vulkan renderer, with keyboard and mouse through SDL2. The 3D world,
sound and video are next (see the roadmap below).

## Build

Requirements: Linux x86-64, CMake 3.20+, GCC 9+ (tested with GCC 13 and
16), SDL2, the Vulkan headers and loader, glslang, zlib, libvorbis, FFmpeg, vkd3d 2.1+ and DXVK
Native's D3D9 library (`../scripts/build-dxvk.sh` builds it; needs meson and
ninja).

```sh
sudo pacman -S --needed cmake gcc sdl2-compat vulkan-headers vulkan-icd-loader glslang zlib libvorbis ffmpeg vkd3d meson ninja   # Arch, CachyOS
scripts/build-dxvk.sh ~/fc-deps/dxvk
```

Running the client also needs a Vulkan 1.3 driver (Mesa or NVIDIA's; any GPU
from roughly 2016 on).

```sh
cmake -S LinuxPort -B build -DCMAKE_BUILD_TYPE=Release -DFARCRY_DXVK_PREFIX=$HOME/fc-deps/dxvk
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
`libfarcry_winbase.so`, the renderers (`xrenderd3d9.so` with a copy of
DXVK's `libdxvk_d3d9.so.0`, `xrendervk.so`, `xrendernull.so`), the `farcry`
client and `farcry_server` executables, and the tests.

Options:

| Option | Default | |
|---|---|---|
| `FARCRY_BUILD_ENGINE` | ON | Engine modules and server. OFF builds only the platform libraries and tests. |
| `FARCRY_BUILD_CLIENT_MODULES` | OFF | CrySoundSystem. It does not build yet (closed FMOD-based library); the client runs silent. |
| `FARCRY_BUILD_D3D9_RENDERER` | ON | Crytek's D3D9 renderer on DXVK (the 3D renderer). OFF: no DXVK/vkd3d needed, menus only. |
| `FARCRY_DXVK_PREFIX` | | Where `build-dxvk.sh` installed DXVK. Not needed if pkg-config finds `dxvk-d3d9`. |
| `FARCRY_GAME_DIR` | | Game folder (with `FCData/`). After each build the game files are copied into its `bin64linux/`. |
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
cp build/bin/*.so* build/bin/farcry /path/to/FarCry/bin64linux/
/path/to/FarCry/bin64linux/farcry
```

It reads the resolution from the game's `system.cfg` (`r_Width`,
`r_Height`, `r_Fullscreen`). `FC_WINDOWED=1` starts in a window whatever
`r_Fullscreen` says. `r_Driver` picks the renderer: by default Crytek's Direct3D 9
renderer on DXVK (`xrenderd3d9.so`), `"Vulkan"` the new Vulkan renderer
(`xrendervk.so`, menus only for now), `"NULL"` none. The client needs the whole installation, including
`FCData/Textures.pak` and `Languages/` (fonts and menu text).

What works at this stage: the menus, the console, mouse and keyboard, 3D
levels (tested on `mp_cliffside`), sound and the Bink videos (intros,
cutscenes).

Console commands can be given on the command line, in quotes, as Far Cry
did on Windows; they run once the game has started. To host a multiplayer
map directly:

```sh
./bin64linux/farcry "g_gametype FFA" "start_server mp_cliffside"
```

Game types are `FFA`, `TDM` and `ASSAULT`; `"connect <address>"` joins a
server.

A gamepad (anything SDL knows as a game controller: Xbox, PlayStation,
Switch Pro and most others) works alongside mouse and keyboard. Far Cry on
PC never had gamepad support, so the pad drives the default keyboard and
mouse controls:

| Gamepad | Default control |
|---|---|
| Left stick | Move (W A S D) |
| Right stick | Look (mouse) |
| Right / left trigger | Fire / zoom (mouse buttons) |
| A / B / X / Y | Jump / crouch / reload / use |
| LB / RB | Grenade / next weapon |
| Left / right stick click | Sprint / prone |
| D-pad up / down / left / right | Fire mode / grenade type / lean left / lean right |
| Start / Back | Menu / scores |

`FC_PAD_LOOK_SPEED` (default 900) sets the look speed; `FC_PAD=0` turns the
gamepad off. Menus are used with the mouse.

Console commands typed in the game console need a leading backslash
(`\g_gametype FFA`, `\start_server mp_cliffside`); without it the line is
sent as chat. For a full log set `log_FileVerbosity = "3"` in `system.cfg`.

For testing, these environment variables are read by the renderers:

| Variable | |
|---|---|
| `FC_SCREENSHOT_FRAMES=60,300` | Save those frames as PNG files. |
| `FC_SCREENSHOT_DIR=dir` | Where to save them (default: the game folder). |
| `FC_QUIT_AFTER_FRAMES=n` | Quit after `n` frames. |
| `FC_EXEC="600:g_gametype FFA;start_server mp_cliffside"` | Run console commands (no backslash) after that frame. Several groups: `"600:cmd|900:cmd"`. Lines starting with `#` run as Lua. On a fast GPU use a frame of a few hundred, so the game has finished starting. |
| `FC_WINDOWED=1` | Start in a window even if `r_Fullscreen` is set (the Vulkan renderer still needs `FC_FULLSCREEN=1` for fullscreen). |
| `FC_VK_VALIDATION=1` | Vulkan renderer: enable the Vulkan validation layer. |
| `FC_VK_DEVICE=i` | Vulkan renderer: use the `i`th Vulkan device instead of the first discrete GPU. |
| `FC_VK_TEST_TEXTURE=path` | Vulkan renderer: draw that game texture over the menu. |

Shaders come from the game's own `Shaders/Cache/` folder where possible: it
holds what Microsoft's and NVIDIA's shader compilers produced on Windows, and
the port reads it with its own assembler. Shaders missing from it are compiled
with vkd3d. Both kinds are kept in `~/.cache/farcry1-linux/`; the game folder
is never written to. Deleting that folder is always safe.

Sound runs through SDL2 (PipeWire, PulseAudio or ALSA, whichever the system
uses). The reverb of indoor areas and caves comes from the game's EAX settings
for each area, and moving sound sources get a Doppler shift when the game's
`s_DopplerEnable` is on.

DXVK's own settings (`DXVK_HUD=fps`, `DXVK_LOG_LEVEL`, a `dxvk.conf` next to
the game) work as usual.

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
| CryGame | yes | Bink videos on FFmpeg (`src/bink/`) |
| XRenderNULL | yes | No JPEG export in 64-bit builds (as on Windows x64) |
| XRenderD3D9 | yes | Crytek's D3D9 renderer on DXVK Native; shaders compiled by vkd3d (`src/d3dx9/`), window on SDL2. The default |
| XRenderVK | yes, 2D | New Vulkan renderer (`src/render_vk/`) for the modernisation stage: menus, fonts, textures |
| CryInput | yes | DirectInput 8 provided on SDL2 (`src/input_sdl/`), with gamepads |
| farcry | yes | Client launcher (`src/launcher/`), replaces `FARCRY/Main.cpp`'s `WinMain` |
| farcry_server | yes | Crytek's Linux dedicated-server `main()` |
| CryAISystem | with the full source | The release lacks the AI's core. With a copy of the complete module, `scripts/add-ai-source.sh` adds it and the real AI is built; otherwise a stand-in without AI characters (`src/null_ai/`) |
| CrySoundSystem | yes | Crytek's module with our own `crysound` (the FMOD 3 API it linked) on SDL2 audio, `src/crysound/`. `-DFARCRY_SILENT_SOUND=ON` builds the silent stand-in instead |
| XRenderOGL | not built | OpenGL renderer; not needed |

"Builds" means it compiles and links, and `check_symbols.sh` finds no
unresolved imports. Tested at run time with the Steam release of the game:
the dedicated server loading `mp_cliffside` (FFA), and the client loading
and drawing `mp_cliffside` with the D3D9 renderer (Mesa llvmpipe).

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
* `src/d3dx9/` — what the D3D9 renderer needs besides DXVK: a D3DX subset
  (math, texture helpers, sphere mesh), shader compilation through vkd3d in
  place of Cg/fxc (`shader_compile.cpp`, `cg_runtime.cpp`) and the window
  calls on SDL2 (`user32_sdl.cpp`). `compat/d3d9/` has the matching headers.
* `src/common/` — test aids shared by the renderers.
* `src/render_vk/` — the Vulkan renderer (see "Renderer design" below).
* `src/null_ai/` — the stand-in AI module.
* `src/bink/` — the Bink video functions CryGame's video panel uses, on FFmpeg.
* `src/crysound/` — the sound library CrySoundSystem links (FMOD 3 API, software mixer on SDL2, with reverb and Doppler).
* `src/null_sound/` — the silent stand-in sound module (`FARCRY_SILENT_SOUND`).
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

* D3D9 renderer: shaders missing from the game's own cache are compiled with
  vkd3d, whose output can differ from the original compilers' (Cg-era
  `ps_1_x` shaders become `ps_2_0`). Not yet checked on a full install:
  water, shadows, HDR and the other effects.
* Vulkan renderer (modernisation): 2D layer only.
* Text input: keys are translated with a US layout; AltGr characters and
  dead keys are not supported yet.
* No clipboard in text fields (it used the Win32 clipboard).

## Renderer design

The faithful port uses Crytek's own `XRenderD3D9` on DXVK Native, so the
game looks and behaves as it did on Windows. What DXVK does not provide is in
`src/d3dx9/`: the D3DX functions the renderer calls, and shader compilation.
The renderer compiled its ~1000 Cg/HLSL shaders at run time with NVIDIA's Cg
and Microsoft's fxc; here vkd3d-shader compiles the same sources to D3D9
bytecode, and the binding listing the renderer parses is generated from the
bytecode's constant table in the format each compiler wrote.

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

The 3D world (`vk_world.cpp`) is a native renderer, not a translation of
Crytek's: it keeps the engine side (materials, shader scripts for sorting,
culling and render state, meshes, and the render item lists the 3D engine
fills every frame) and draws those lists with its own shaders.

* Geometry stays in the engine's system-memory copies, which game code reads
  and writes; the GPU holds mirrors in a few large sub-allocated buffers.
  Data updated every frame (skinned characters, particles) goes through a
  per-frame ring instead. Video buffers are created on demand through
  `mfCheckUpdate`, as the D3D9 pipeline does.
* `EF_EndEf3D` sorts the lists as D3D9 does and draws each item by its render
  element type. Materials load through the real shader system (the NULL
  renderer hands out the default shader for everything); material textures
  are loaded on first use.
* Terrain sectors carry their texture in the render element and generate
  texture coordinates from the position (the planes are in the element's
  custom data). The renderer also hands the 3D engine its frame number and its
  view and projection matrices: the engine's culling, occlusion and
  "drawn this frame" bookkeeping depend on them (without them every brush, the
  level's static architecture, was culled).
* Characters are skinned on the CPU just before drawing, once per object and
  frame, as in the D3D9 pipeline. Materials marked NoDraw (collision and
  physics proxies) are skipped; the Vulkan build loads the shader scripts for
  that (patch 0019), but not the D3D/Cg hardware scripts. Foliage is cut out
  by the material's alpha reference, or at alpha 128 for the plant
  templates (patch 0020).
* Sky box; water: the sea is our own shader (travelling waves lighting the
  surface, sun sparkle, deeper colour offshore; the low-spec texture the game
  names is not in the retail data), beach foam and sea floor after the
  simplest techniques of the water shaders; linear distance fog from the engine's fog
  settings, and particles, decals and muzzle flashes (the polygons the game
  hands over during the frame). The first-person weapon is drawn with its
  own camera and depth range, as in D3D9.
* Lighting: lightmaps on the level's architecture, the sun, ambient and
  dynamic lights on everything with normals (normal maps where the material
  has one), terrain detail layers. Sun shadows from one shadow map that
  follows the camera (vegetation, characters and vehicles cast;
  e_shadow_maps 0 turns them off). Distant trees stay models out to about the
  fog distance (e_vegetation_sprites_distance_ratio 3). Screen effects:
  CryVision, flash bang, colour transfer, fades. r_FSAA 1 smooths edges with
  a post pass (the HUD stays sharp).
* Stages: 1 models, 2 terrain and architecture, 3 lighting, 4 sky, water,
  particles, fog, 5 shadows and screen effects, and anti-aliasing: done.
  Not drawn yet: blur, glare, motion blur and depth of field; ray tracing.

`FC_VK_DEBUG=1` prints per-frame counts of render items and draws;
`FC_VK_DEBUG=2` also lists, every 300 frames, each material drawn with its
texture and draw mode.
`FC_VK_SKIP=name,name` skips materials whose shader name starts with one of
those prefixes (for finding which object draws wrong).

## Roadmap

The aim is first a faithful port (the game running on Linux as it did on
Windows), then modernisation. Where port work would otherwise have to be
redone later, it is done the modern way now.

1. **Foundation** (done): build system, Win32 emulation, case-insensitive
   files, server entry point.
2. **Milestone 1** (done): a level loads and runs headless (NULL renderer).
3. **Parallel tracks:**
   * **Renderer:** done for the faithful port: Crytek's D3D9 renderer runs on
     DXVK Native (Direct3D 9 on Vulkan) and draws levels. Next: checking
     all effects on a full install. The new Vulkan renderer (2D so far)
     continues in the modernisation stage.
   * Done: SDL2 window and input, client launcher. Still to do: OpenAL
     audio, cutscene video (Bink/DivX), gamepads.
   * AI: the missing source has to be found or the AI rebuilt for
     single-player.
   * Networking: LAN and direct-IP play. Internet play (Ubisoft's master
     servers) is dropped for now.
4. **Milestone 2:** first playable level. Then validation and packaging.
5. **Milestone 3:** fully playable on Linux.
6. **Modernisation:** widescreen and adjustable field of view, high refresh
   rates (game timing and physics decoupled from frame rate), the new Vulkan
   renderer replacing D3D9-on-DXVK, with visual upgrades (render distance,
   ray tracing), code clean-up (removing `-fpermissive`, fixing hidden
   warnings), and optionally multithreading.
