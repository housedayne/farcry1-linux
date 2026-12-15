# Changes to the original engine sources

Every edit made outside `LinuxPort/` for the Linux build, with the reason.
Windows code paths are left as they were unless noted.

## Mechanical: `#include` spelling (≈450 files)

Done with `LinuxPort/tools/fix_includes.py` (safe to re-run; it reports what
it could not resolve). It rewrites each `#include` to the on-disk letter case
and `/` separators
(for example `"stdafx.h"` → `"StdAfx.h"`, `<ilog.h>` → `<ILog.h>`,
`"..\CryCommon\File.h"` → `"../CryCommon/File.h"`). Only includes that resolve
to a file in the tree were touched; system and Windows SDK headers were left
alone. Windows builds are unaffected (NTFS is case-insensitive and accepts `/`).

## Files that Crytek's Linux build used but the source release lacks

| File | What it is |
|---|---|
| `CryCommon/WinBase.h` (new) | The Win32 subset the `LINUX` code paths include. Implemented in `LinuxPort/src/winbase_posix.cpp`. |
| `CryPhysics/validator.h` (new) | Physics validation macros; moved out of `utils.h`, same definitions as Windows. |
| `CryCommon/Splash.h` (new) | `enum eSplashType`, shared by `IRenderer.h` and `I3DEngine.h`. |
| Helpers in `WinBase.h` | `fopen_nocase`, `comparePathNames`, `getFilenameNoCase`, `adaptFilenameToLinux`, `replaceDoublePathFilename`, `compareTextFileStrings`, `RemoveCRLF` — signatures taken from their call sites. |
| `FarCry_WinSV/LinuxConsole.h` (new) | `AllocConsole`, `kbhit`, `readch` for the server console (termios). |
| `CryCommon/WinInetLinux.h` (new) | WinInet stand-in for `HTTPDownloader`; downloads fail cleanly (see below). |

## Bugs in Crytek's Linux headers

* `LinuxSpecific.h`: `InterlockedIncrement/Decrement` locked a `static` mutex —
  a different mutex in every source file — so they were not atomic, and re-read
  the value after unlocking. Now GCC atomics; `InterlockedExchange`,
  `InterlockedExchangeAdd`, `InterlockedCompareExchange` added.
* `LinuxSpecific.h`: mixed-type `min`/`max`/`__min`/`__max` returned
  `const S&`, a dangling reference whenever the second argument was converted.
  They now return by value.
* `LinuxSpecific.h`: `#define PHYSICS_EXPORTS` for every module (only
  CryPhysics should have it); `#define __TIMESTAMP__` redefined a compiler
  macro; `#include </usr/include/...>` absolute paths. All removed.
* `CryLibrary.h`: `GetModulePath()` returned `getenv("MODULE_PATH")`, and
  `string(NULL)` crashed when it was unset — now falls back to the
  executable's directory. Debug builds loaded `<name>_debug.so` while
  `CryMemoryManager.h` always opened `crysystem.so`; one name is used now.

## Bugs in the original engine (all platforms)

* `CrySystem/CryPak.cpp` `AdjustFileName`: `bFoundInPak=false` set the
  *pointer* to null (MSVC accepted `false` as a null pointer), so the function
  never reported whether a file was found in a pak and the caller read an
  uninitialised `bool`. Now `*bFoundInPak=false`.
* `RenderDll/Common/Textures/TexMan.cpp`: the `CTexMan` constructor did not
  initialise its 59 default-texture pointers (`m_Text_NoTexture`, …). With
  the NULL renderer, `EF_LoadTexture` returns `m_Text_NoTexture` whenever it
  is non-NULL, so leftover memory became the placeholder texture and crashed
  the first caller (the console); the destructor releases all of them too. It
  worked on Windows, and in unoptimised Linux builds, because that memory
  happened to be zero. All are set to NULL in the constructor now.
* `CryEntitySystem/Entity.cpp`: `psb.wind*psb.airResistance>0` compared a
  `Vec3` with 0 through `Vec3`'s implicit `float*` conversion, so it was always
  true. Rewritten to the behaviour Windows actually had, with a comment.

## Modern C++ / GCC (behaviour unchanged)

* Friend functions used outside their class (pre-standard "friend
  injection"): namespace-scope declarations or definitions added for
  `GetPlane`, `GetTranslationMat`; call sites of `GetTransposed44` with a
  `Matrix33`/`Matrix34` argument convert to `Matrix44` explicitly.
* Explicit specialisations given `template<>` (`Cry_Vector3.h`, `I3DEngine.h`,
  `CryPhysics/polynomial.h`, `CryMovie/AnimSplineTrack.h`).
* Names used before declaration in templates (`Snap_s180`, `isneg`,
  `is_valid`): forward declarations, or definitions reordered.
* Dependent base class names in `CryMovie/Spline.h` (`TCBSpline`): `typename`
  and `using` declarations.
* Classes only named by a `friend` declaration (`CUIScreen`, `CryModelState`):
  forward declarations.
* `NULL` (GCC's `__null`, a `long`) compared with smart pointers was ambiguous:
  `long` overloads in `smartptr.h`, `CryMovie/smartptr.h`, `IXml.h`
  (Crytek's own attempt was commented out).
* `std::hash_map`/`hash_set`: aliases of `std::unordered_map`/`set` in
  `platform.h` (after the memory-manager include, as that file requires).
* `XServer.cpp`: `return false` from a function returning a pointer → `NULL`.
* `Movie.cpp`: a temporary bound to a non-const reference → named local.
* `CryMemoryManager.cpp`: `<new.h>` → `<new>` on Linux.
* `CPUDetect.cpp`, `RenderPCH.h`: `__rdtsc` from `<x86intrin.h>`; `rdtscl` (a
  Linux kernel macro, never available to programs) replaced.
* `CPUDetect.h`: `IsAMD64()` also recognises GCC's `__x86_64__`.
* `SystemRender.cpp`: `EF_Query()` returns an int inside a `void*`; compared
  as `INT_PTR`.
* `NvTriStrip` headers: include `<stddef.h>`/`<string.h>` themselves.

## Linux configuration choices

* `ProjectDefines.h`: `NOT_USE_UBICOM_SDK` on Linux. The Ubi.com SDK is
  Windows-only binaries and the service is shut down. (Crytek's `LINUX64`
  configuration already disabled PunkBuster, Bink and DivX.)
* `SystemCFG.cpp`: Linux reports the same file/product version as Windows
  reads from `CrySystem.rc` (1.1.3.1395) instead of the hard-coded 1.1.1.x,
  since versions are compared for network and save compatibility.
* `HTTPDownloader.h`: uses `WinInetLinux.h`; every download fails with
  `HTTP_STATE_ERROR` and the script's `OnError` runs. The servers it contacted
  are offline; a libcurl version can replace the header later.
* `GameLoading.cpp`: on Linux, save-game paths keep `/` (Windows converted
  them to `\` for `MakeSureDirectoryPathExists`, which now accepts both).
* `physinterface.h`: no longer includes `validator.h` outside CryPhysics.
* `Renderer.cpp`: call to the missing `NotifySystemOnQuit()` removed.
* `CCPEndpoint.cpp`: its fallback `GetCurrentProcessId()` is not compiled on
  Linux (WinBase.h provides it).

## Running without the original AI module

* `SystemInit.cpp` `InitAISystem`: loads the AI module without quitting when
  it is missing. `LoadDLL`'s default (quit if not found) made the function's
  own "no AI module" branch unreachable: the server shut down on its first
  frame.
* `XSystemBase.cpp`: AI anchors from the level file are skipped when
  `CreateAIObject` returns NULL, as waypoints already were (the result was
  used without a check).
* `ScriptObjectSystem.cpp` `IndoorSoundAllowed`: without the AI navigation
  graph, sound is allowed (as for outdoor positions) instead of dereferencing
  NULL.
* The null AI module itself is new code in `LinuxPort/src/null_ai/`.

## Dedicated server (`FarCry_WinSV/FarCry_WinSV.cpp`, Linux `main()`)

* Removed `umask(0)`, which made every file the server wrote world-writable.
* Removed `SetFileAttributes(dir, 0x777)` calls. They were meant as
  `chmod 777`; as a Win32 attribute value 0x777 includes the read-only bit.
* Path setup rewritten: module path from the executable's real location
  (`GetModuleFileName`), working directory set to its parent (the game
  folder). Previously the module path came from the current directory with
  ~150 lines of `$PATH`/symlink fallbacks.
* `CopyPunkBusterFiles()` compiled only when PunkBuster is enabled.
