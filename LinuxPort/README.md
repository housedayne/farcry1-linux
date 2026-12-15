# Far Cry 1 — Linux port

Native 64-bit Linux build of the Far Cry 1 engine from this source release.
**Not playable yet.** The foundation is in place: the engine modules a
dedicated server needs compile and link on Linux, together with Crytek's own
Linux server `main()`. Graphics, input and audio for the client still have to
be ported (see the roadmap below).

## Build

Requirements: Linux x86-64, CMake 3.20+, GCC 9+ (tested with GCC 13).

First apply the patches to your source tree (`scripts/apply.sh`, see the
top-level README). Then, either with `LinuxPort/` inside the source tree or
from a separate checkout:

```sh
cmake -S LinuxPort -B build -DCMAKE_BUILD_TYPE=Release \
      -DFARCRY_SOURCE_ROOT=/path/to/Far-Cry-1-Source-Full   # omit if LinuxPort/ is inside it
cmake --build build --parallel
ctest --test-dir build --output-on-failure
LinuxPort/tools/check_symbols.sh build/bin     # every module's imports are satisfied
```

Everything lands in `build/bin/`: the engine modules (`crysystem.so`,
`cryphysics.so`, …, lowercase, as the engine's Linux code loads them),
`libfarcry_winbase.so`, the `farcry_server` executable and the tests.

Options:

| Option | Default | |
|---|---|---|
| `FARCRY_BUILD_ENGINE` | ON | Engine modules and server. OFF builds only the platform libraries and tests. |
| `FARCRY_BUILD_CLIENT_MODULES` | OFF | CryInput and CrySoundSystem. They do not build yet (DirectInput, closed FMOD-based library). |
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
itself. Game files are found regardless of letter case.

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
| farcry_server | yes | Crytek's Linux dedicated-server `main()` |
| CryAISystem | **no** | 13 of its 21 source files are missing from this release (see below) |
| CryInput | no | DirectInput 8; needs an SDL2 backend |
| CrySoundSystem | no | Links Crytek's closed `crysound` (FMOD 3) library; needs an OpenAL backend |
| XRenderOGL | not attempted | OpenGL renderer (≈60k lines), uses wgl, Cg and NVIDIA-only extensions |
| Launcher (`FARCRY/Main.cpp`) | not attempted | Windows client `WinMain` |

"Builds" means it compiles and links, and `check_symbols.sh` finds no
unresolved imports. Nothing has been run against game data yet.

### Missing AI source

`CryAISystem.vcproj` lists 21 files; only 8 are in this release. The core —
`CAISystem.cpp`, `AIObject.cpp`, `GoalOp.cpp`, `GoalPipe.cpp`,
`CryAISystem.cpp`, `AIPlayer.cpp`, `AIVehicle.cpp`, `Formation.cpp`,
`CTriangulator.cpp` and others — is absent, so enemy AI cannot be built from
this source. CrySystem tolerates a missing `cryaisystem.so` at start-up (it
continues without an AI system), so the headless milestone is not blocked;
single-player is.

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
  `<direct.h>`), searched after the system headers.
* `tests/` — `platform_tests` and `winbase_tests`. They do not use `assert`,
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

## Roadmap

1. **Foundation** (this work): build system, Win32 emulation, case-insensitive
   files, server entry point. *Next:* run the server against game data and fix
   what breaks at run time.
2. **Milestone 1:** a level loads and runs headless (NULL renderer).
3. **In parallel:** OpenGL renderer + SDL2 window, SDL2 input, OpenAL audio,
   video (Bink), AI (missing source), client launcher.
4. **Milestone 2:** first playable level. Then validation and packaging.
