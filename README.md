# Far Cry 1 for Linux

A native 64-bit Linux port of the Far Cry 1 engine.

**This repository contains only the port's own work.** It does not include
the Far Cry source code or any game files. To use it you need:

* your own copy of the Far Cry 1 source tree (`Far-Cry-1-Source-Full`), and
* a legally owned copy of the game for its data files.

**Status: not playable yet.**

* The dedicated server runs: it loads the multiplayer map `mp_cliffside` from
  the retail game data and keeps it running headless.
* The game client starts, shows the menus and **renders 3D levels** through
  Crytek's original Direct3D 9 renderer running on DXVK (Direct3D 9 on
  Vulkan), with keyboard, mouse, gamepad, sound and the intro and cutscene
  videos. Tested so far on the multiplayer map `mp_cliffside`.
  Single-player needs the AI's complete source (see Known blockers).

**Plan:** first a faithful port, then modernisation (widescreen, high refresh
rates, visual upgrades). For the faithful port the game uses its own D3D9
renderer through DXVK, so it looks as it did on Windows. A new renderer
written directly on Vulkan (`LinuxPort/src/render_vk`, in progress: menus and
textured models so far) will replace it during modernisation, to carry those
upgrades. See [LinuxPort/README.md](LinuxPort/README.md)
for module-by-module status and the full roadmap.

## Contents

| Path | |
|---|---|
| `LinuxPort/` | Build system (CMake), Win32 emulation (`winbase_posix.cpp`), platform layer, tests, tools, docs |
| `patches/` | Changes to the original engine files, applied to your source tree |
| `scripts/apply.sh` | Checks a source tree and applies the patches |
| `LinuxPort/docs/ENGINE_CHANGES.md` | Every change to the original engine sources, with the reason |

## Build

Requirements: Linux x86-64, git, CMake 3.20+, GCC 9+ (tested with GCC 13 and
16), SDL2, the Vulkan headers and loader, glslang, zlib, libvorbis, FFmpeg, vkd3d 2.1+ (its HLSL
shader compiler replaces Microsoft's and NVIDIA's) and, to build DXVK,
meson and ninja:

```sh
sudo pacman -S --needed git cmake gcc sdl2-compat vulkan-headers vulkan-icd-loader glslang zlib libvorbis ffmpeg vkd3d meson ninja   # Arch, CachyOS
```

(On Arch-based systems `zlib` may already be provided by `zlib-ng-compat`;
that is fine. On Debian/Ubuntu the vkd3d in the archive may be older than
2.1.)

DXVK Native's Direct3D 9 library is built once with the script (a few minutes):

```sh
farcry1-linux/scripts/build-dxvk.sh ~/fc-deps/dxvk
```

```sh
git clone <this repository> farcry1-linux
farcry1-linux/scripts/apply.sh /path/to/Far-Cry-1-Source-Full     # patches it in place

cmake -S farcry1-linux/LinuxPort -B build -DCMAKE_BUILD_TYPE=Release \
      -DFARCRY_SOURCE_ROOT=/path/to/Far-Cry-1-Source-Full \
      -DFARCRY_DXVK_PREFIX=$HOME/fc-deps/dxvk \
      -DFARCRY_GAME_DIR=/path/to/FarCry        # optional: copy the build into the game
cmake --build build --parallel 6     # about one job per 5 GB of RAM
ctest --test-dir build --output-on-failure
farcry1-linux/LinuxPort/tools/check_symbols.sh build/bin
```

The patches are numbered and applied in order, each against the result of
the previous one, so a tree patched by an earlier version of this repository
can be updated by running `apply.sh` again. `apply.sh` refuses to touch a
tree the patches do not match. Back up your tree first if you want to keep
an unpatched copy.

## Running the game client

```sh
mkdir -p /path/to/FarCry/bin64linux
cp build/bin/*.so* build/bin/farcry /path/to/FarCry/bin64linux/
/path/to/FarCry/bin64linux/farcry
```

To host a multiplayer map straight away:
`bin64linux/farcry "g_gametype FFA" "start_server mp_cliffside"`.
A gamepad works too; see [LinuxPort/README.md](LinuxPort/README.md) for its
layout.

`build/bin` includes a copy of DXVK's `libdxvk_d3d9.so.0`, which goes into
the same folder. With `-DFARCRY_GAME_DIR=/path/to/FarCry` the build does this
copy itself every time.

The renderer is chosen with `r_Driver` in `system.cfg`: the default is the
Direct3D 9 renderer on DXVK; `r_Driver = "Vulkan"` selects the new Vulkan
renderer (in progress: menus and textured models, no terrain or lighting yet)
and `r_Driver = "NULL"` draws nothing.

`/path/to/FarCry` is your game installation; it needs to be complete
(including `FCData/Textures.pak` and `Languages/`). The resolution comes
from the game's `system.cfg` (`r_Width`, `r_Height`, `r_Fullscreen`); if a
bad setting leaves the screen unusable, `FC_WINDOWED=1` starts in a window
whatever `r_Fullscreen` says. A Vulkan 1.3 driver is required (current Mesa or NVIDIA
drivers). Testing options are listed in
[LinuxPort/README.md](LinuxPort/README.md#running-the-game-client).

### Widescreen and field of view

Screens wider than 4:3 show more at the sides ("Hor+") instead of losing the
top and bottom as the original did. Settings (console, or `game.cfg`):

| Setting | Default | |
|---|---|---|
| `cl_fov` | `90` | Field of view in degrees (60-130), as at 4:3; 90 is the original. Scope zoom keeps its ratios. |
| `r_WidescreenHUD` | `1` | HUD and menus keep their 4:3 shape, centred; `0` stretches them as the original did. |

### High refresh rate

The engine has no frame-rate limit of its own, and in fullscreen it uses
the highest refresh rate the screen offers at that resolution.

| Setting | Default | |
|---|---|---|
| `r_VSync` | `0` | `1` waits for the screen's refresh: no tearing, frame rate at most the refresh rate. Works windowed and fullscreen, and can be switched while playing. (The original ignored it.) |
| `sys_MaxFPS` | `0` | Caps the frame rate (e.g. `144`); `0` is no cap. Useful without `r_VSync`. |

### Render distance

| Setting | Default | |
|---|---|---|
| `e_view_dist_scale` | `1` | Render distance, 1-8 (1 = original). Multiplies the level's view distance and how far objects, vegetation (before it turns into flat sprites) and full model detail reach. Can be changed while playing; `2`-`3` removes most pop-in. |
| `e_fog_dist_scale` | `1` | Pushes the level's fog back, 1-8. Fog sets each level's mood, so it is separate and left as designed by default. |

The game's own *Very High* settings (`e_obj_view_dist_ratio 150`,
`e_vegetation_sprites_distance_ratio 3`) stay the base these multiply.

## Running the dedicated server

```sh
mkdir -p /path/to/FarCry/bin64linux
cp build/bin/*.so build/bin/farcry_server /path/to/FarCry/bin64linux/
rm /path/to/FarCry/bin64linux/fcprobe.so          # test library, not needed
/path/to/FarCry/bin64linux/farcry_server
```

`/path/to/FarCry` is your game installation (the folder with `FCData/` and
`Levels/`). Game files are found regardless of letter case. At the server's
`>` prompt:

```
g_gametype FFA
start_server mp_cliffside
```

The game type must be one the map supports (`mp_cliffside`: FFA or TDM).
`quit` stops the server.

## Known blockers

* **AI source missing from the release:** 29 of CryAISystem's 50 files,
  including the AI's core, are not in the source release. Without them a
  stand-in AI module is built: enough for multiplayer, but single-player has
  no enemies. If you have a copy of the complete module (a `CryAISystem`
  folder or a .zip of it), add it before building:

  ```sh
  farcry1-linux/scripts/add-ai-source.sh /path/to/CryAISystem.zip /path/to/Far-Cry-1-Source-Full
  ```

  It copies only the missing files and applies the port's small Linux fixes
  to them (`patches/ai/`); the AI source itself is not part of this
  repository.
* **Shaders** come from the game's own `Shaders/Cache` (the original
  compilers' output); shaders missing from it are compiled with vkd3d, whose
  output can differ.

## License

The port's own work in this repository is licensed under the
[PolyForm Noncommercial License 1.0.0](LICENSE.md): anyone may use, copy,
change and share it for free, for any noncommercial purpose. Selling it or
using it commercially is not allowed.

This license covers only what the port's contributors wrote. It does not
cover, and cannot grant any rights to, the Far Cry source code or game: the
original lines that appear inside `patches/` (as context, or as edited or
moved code) and the game itself remain the property of Crytek and Ubisoft.
