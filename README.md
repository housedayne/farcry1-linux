# Far Cry 1 for Linux

A native 64-bit Linux port of the Far Cry 1 engine.

**This repository contains only the port's own work.** It does not include
the Far Cry source code or any game files. To use it you need:

* your own copy of the Far Cry 1 source tree (`Far-Cry-1-Source-Full`), and
* a legally owned copy of the game for its data files.

**Status: not playable yet.** The dedicated server runs on Linux: it loads
the multiplayer map `mp_cliffside` from the retail game data and keeps it
running headless (no graphics, no AI characters). Graphics, input and audio
come next.

**Plan:** first a faithful port, then modernisation (widescreen, high refresh
rates, visual upgrades). The renderer is being written new, on OpenGL 3.3+, so
it can carry those upgrades later. See [LinuxPort/README.md](LinuxPort/README.md)
for module-by-module status and the full roadmap.

## Contents

| Path | |
|---|---|
| `LinuxPort/` | Build system (CMake), Win32 emulation (`winbase_posix.cpp`), platform layer, tests, tools, docs |
| `patches/` | Changes to the original engine files, applied to your source tree |
| `scripts/apply.sh` | Checks a source tree and applies the patches |
| `LinuxPort/docs/ENGINE_CHANGES.md` | Every change to the original engine sources, with the reason |

## Build

Requirements: Linux x86-64, git, CMake 3.20+, GCC 9+ (tested with GCC 13).

```sh
git clone <this repository> farcry1-linux
farcry1-linux/scripts/apply.sh /path/to/Far-Cry-1-Source-Full     # patches it in place

cmake -S farcry1-linux/LinuxPort -B build -DCMAKE_BUILD_TYPE=Release \
      -DFARCRY_SOURCE_ROOT=/path/to/Far-Cry-1-Source-Full
cmake --build build --parallel
ctest --test-dir build --output-on-failure
farcry1-linux/LinuxPort/tools/check_symbols.sh build/bin
```

The patches are numbered and applied in order, each against the result of
the previous one, so a tree patched by an earlier version of this repository
can be updated by running `apply.sh` again. `apply.sh` refuses to touch a
tree the patches do not match. Back up your tree first if you want to keep
an unpatched copy.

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

* **AI source missing:** 13 of CryAISystem's 21 files are not in the source
  release, including its core. A stand-in AI module with no AI behaviour is
  built instead, which is enough for multiplayer maps; single-player needs
  the AI found or rebuilt.
* **Renderer, input, audio, video** still use Windows-only APIs or closed
  libraries (Direct3D/wgl, DirectInput, Crytek's FMOD-based sound library,
  Bink) and need new backends.

## License

The port's own work in this repository is licensed under the
[PolyForm Noncommercial License 1.0.0](LICENSE.md): anyone may use, copy,
change and share it for free, for any noncommercial purpose. Selling it or
using it commercially is not allowed.

This license covers only what the port's contributors wrote. It does not
cover, and cannot grant any rights to, the Far Cry source code or game: the
original lines that appear inside `patches/` (as context, or as edited or
moved code) and the game itself remain the property of Crytek and Ubisoft.
