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

## Compiler flags that keep the original code working

Set for all engine code in `cmake/EngineModules.cmake`, each because the
original code relies on behaviour that modern compilers optimise away:

* `-fno-strict-aliasing`: floats, ints and pointers are type-punned freely.
* `-fno-delete-null-pointer-checks`: some code compares `this` with NULL.
* `-fwrapv`: signed overflow is relied on in hashing and fixed-point code.
* `-fno-lifetime-dse` (GCC): classes such as `STexPic`, `CTexMan` and
  `CRenderer` zero-fill their memory in their own `operator new` and leave
  members uninitialised in the constructor. GCC may delete that zero-fill
  before the constructor runs; GCC 16 does, and the client crashed on its
  first texture (`STexPic::Unlink` through a garbage pointer).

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

## Game client (patch 0003)

Crytek's Linux build was only the dedicated server, so several client parts
were compiled out on Linux.

* **Input** (`CryInput/`): the DirectInput code paths, guarded by `WIN32`,
  now also build on Linux (`#if defined(WIN32) || defined(LINUX)`) against
  `LinuxPort/compat/include/dinput.h`, whose DirectInput 8 subset is
  implemented on SDL2 by `LinuxPort/src/input_sdl/dinput_sdl.cpp`.
  `Joystick.cpp` (Win32 multimedia joystick API) is replaced by a stub;
  gamepads will come through SDL. Small compile fixes: `<algorithm>` for
  `std::find`; Linux `swprintf` takes a buffer size; an MSVC 6 `for`-scope
  variable.
* **Renderer selection** (`IRenderer.h`, `SystemInit.cpp`): new
  `R_VK_RENDERER`. On Linux every `r_Driver` value except `NULL` opens
  `xrendervk.so` (the configs from Windows installs say `Direct3D9`).
* **Vulkan renderer hook** (`XRenderNULL/NULL_System.cpp`): when the NULL
  renderer's sources are built as `xrendervk.so` (`XRENDERVK` defined), the
  module constructor creates `CVKRenderer` (`LinuxPort/src/render_vk/`,
  derived from `CNULLRenderer`). The NULL renderer itself is unchanged.
* **Movie system** (`SystemInit.cpp`, `CryGame/Game.cpp`, `XSystemClient.cpp`,
  `XSystemServer.cpp`, `GameLoading.cpp`): `crymovie.so` is loaded on Linux
  for the client (still skipped for the dedicated server), and CryGame's
  `#if !defined(LINUX)` blocks around it are removed: the movie user (camera
  and sound hooks for cutscenes), sequence reset, pause and subtitle calls.
* **Saving with no movie system** (`GameLoading.cpp`): saving and loading
  used `GetIMovieSystem()` without a NULL check; it is NULL on a dedicated
  server. Guarded (all platforms).
* **Frame limiter** (`Game.cpp`): the `Sleep` for `g_maxfps` was compiled out
  on Linux, so a frame cap made the game busy-wait. It now sleeps as on
  Windows.
* **Surface materials** (`XSurfaceMgr.cpp`): `mat_default` and `mat_water`
  are loaded on Linux too, as on Windows (this was skipped on Linux).
* **Wide strings** (`StringTableMgr.cpp`), bugs in Crytek's Linux code:
  * `AppendToUnicodeString` used `swprintf(L"%S", char*)`. Windows' wide
    printf reads `%S` as a narrow string; glibc reads it as a wide one, so
    every UI string not in the string table came out as garbage. Now widened
    byte by byte, as Windows did for the Latin-1 script text.
  * `AppendToAsciiString` passed a narrow string to `sprintf("%S")`, which
    expects a wide string on both systems. Now a plain copy on Linux.
  * String-table text (UTF-8 XML) went through `mbstowcs`, which depends on
    the process locale ("C", ASCII only, unless changed). Replaced by an
    explicit UTF-8 decoder.
* **Texture manager shutdown** (`RenderDll/Common/Textures/TexMan.cpp`), a
  bug in the original engine: `Shutdown()` releases all 16 custom cube-map
  slots but only 8 are ever filled; the rest held garbage, and Release
  builds crashed on quit. The constructor now clears every environment-map
  slot, like the texture pointers fixed for milestone 1.

## Found with AddressSanitizer (patch 0004)

Bugs in the original engine, all platforms:

* `CryCommon/VertexFormats.h`: `gBufInfoTable` had 14 entries for 17 vertex
  formats, so `GetVertBufComps` read past the end of the table for the last
  three (at renderer start-up, for every renderer). Entries added.
* `CrySystem/Log.cpp`, `SystemWin32.cpp`: `strcpy(buf, buf+n)` to drop a
  prefix. Overlapping `strcpy` is undefined and can garble the text with
  optimised C libraries; now `memmove`.
* `CrySystem/XConsoleVariable.cpp`: `Set()` copied a string onto itself
  when `Refresh()` passed the variable's own buffer; skipped now.


## Direct3D 9 renderer on DXVK (patch 0005)

Bugs in the original engine that only show on Linux:

* MSVC's `%I64x`/`%I64d` in `printf`/`scanf` formats (render shaders,
  CrySystem, CryNetwork). glibc reads `I64` as "locale digits, width 64",
  so `sprintf(str32, "(%I64x)", mask)` overflowed a 32-byte buffer (crash
  while naming the shader cache) and `sscanf("%I64x")` kept only 32 bits of
  shader mask values. Now `%llx`/`%lld`.
* `DriverD3D9.h`: `static BindNULL(int)` had no return type. MSVC took it as
  `int` and ignored the missing `return`; GCC (with `-fpermissive`) did the
  same but put a trap at the end of the function ("Illegal instruction").
  Now `void`. `LinuxPort/tools/find_traps.sh` lists every such trap in the
  built modules.
* `Cry3DEngine/StatObjCompiler.cpp`: `CompileInNeeded()` had no `return` when
  `WIN32` is not defined; now returns `true` (no resource compiler on
  Linux; the files are used as they are).

Port changes:

* `CREFlashBang.cpp`, `CREMotionBlur.cpp`, `Shaders/Parser.cpp`: earlier
  patches compiled these out for `LINUX` because only the NULL renderer was
  built. They are now compiled out only for the NULL renderer.
* `RenderDll/XRenderD3D9`:
  * `D3DCGVProgram.h`, `D3DCGPShader.h`: on Linux, shaders are compiled by
    `FcCompileShader` (vkd3d-shader, `LinuxPort/src/d3dx9/shader_compile.cpp`)
    instead of running `fxc.exe`/`cgc.exe` or the Cg runtime. Vertex programs
    are compiled row-major as fxc's `/Zpr` did; `ps_1_x` targets become
    `ps_2_0` (vkd3d cannot write `ps_1_x`). The original code stays for Windows.
  * `D3DSystem.cpp`: uses DXVK's SDL2 window system; windowed unless
    `FC_FULLSCREEN=1` (as with the Vulkan renderer); no splash bitmap.
  * `DriverD3D9.cpp`: closing the window quits the game; test aids
    (screenshots, console commands, quit after N frames).
  * `CG/cgD3D9.h`, `DriverD3D9.h`, `DynamicIB.h`, `D3DHDRRender.cpp`,
    `D3DRendPipeline.cpp`, `D3DTextures.cpp`: type and declaration fixes for
    GCC (temporaries bound to non-const references, `goto` over an
    initialisation, an aligned static matrix, an interface type).
  * `Renderer.cpp`, `JpgImage.cpp`: NVIDIA's DXT library and Intel's JPEG
    library are Windows-only; the in-tree libjpeg 6 decoder is used, as on
    Windows x64.
* `CrySystem/SystemInit.cpp`: renderer selection by `r_Driver`: D3D9 (the
  default, `xrenderd3d9.so`), `"Vulkan"` (`xrendervk.so`), `"NULL"`.

## Sound stand-in, shader cache, new files (patch 0006)

* `CrySystem/SystemInit.cpp`: Crytek's Linux code (written for the dedicated
  server) never created a sound system. The game client calls the sound and
  music systems in about 60 places without checking for NULL; the first one
  hit was closing the in-game menu (`CXGame::MenuOff`, crash on Esc). The
  client now loads `crysoundsystem.so` as on Windows. Until the OpenAL
  module exists, that is a silent stand-in (`LinuxPort/src/null_sound/`).
  The server does not call `InitSound` and is unchanged.
* `RenderDll/Common/Shaders/ShaderCore.cpp`: compiled shaders are cached in
  `$XDG_CACHE_HOME/farcry1-linux/shaders-d3d9-<n>/` (default
  `~/.cache/…`) instead of the game's `Shaders/Cache/`. A game folder can
  hold a cache written on Windows; its entries are fxc/cgc assembly listings,
  which this build cannot load, so about 60 shaders (fog, shadows, glare,
  water, …) failed. The number changes whenever the shader compiler's output
  changes. The Steam folder is no longer written to.
* `CrySystem/CryPak.cpp` (`AdjustFileName`): for a file that does not exist
  yet, the folders that do exist are now matched case-insensitively. The
  engine lowercases some names (shader cache files), so a new file went to a
  lowercase folder that did not exist next to the real one, the open failed,
  and the binary shader cache code then used the missing file handle (crash
  loading the player model).

## Shaders from the game's own cache (patch 0007)

The renderer compiled its shaders at run time with Microsoft's fxc and NVIDIA's
cgc, and kept the results in `Shaders/Cache/` (text listings `.cgps`/`.cgvp`,
hand-tuned assembly `.cgasm`, binary caches `.cgbin`). The Steam release ships
that folder. Compiling the same sources with vkd3d gave visibly different
results on NVIDIA's code paths (red vegetation under shadow maps, black
terrain on the Shader Model 2 path, wrong water), so the original compilers'
output is now used where it exists, and vkd3d only for shaders the cache lacks.

* `LinuxPort/src/d3dx9/d3d9_asm.cpp`: a Direct3D 9 shader assembler (vs/ps
  1.x-3.0), used by `D3DXAssembleShader`. Checked against all 626 D3D9
  listings of the Steam release's cache with `tools/asm_roundtrip.cpp`:
  every instruction matches vkd3d's disassembly of the result.
* `RenderDll/Common/ResFile.h`: `SFileResHeader::ofs_first` is 4 bytes on
  Linux, as in the 32-bit Windows files (`long` is 8 bytes on 64-bit Linux),
  so `.cgbin` files written on Windows can be read.
* `ShaderCore.cpp` (`CShader::ImportCacheFiles`), `D3DCGPShader.cpp`,
  `D3DCGVProgram.cpp`: on first use, a shader's cache entries are copied from
  the game folder's `Shaders/Cache/` to the user's cache; the engine then
  works with the copy (the game folder stays untouched). The source-file time
  check is skipped on Linux (copied files cannot carry the source's time and
  `SetFileTime` is a no-op); the compiler version line is still checked. The
  user cache folder is now `shaders-d3d9-2`.

## Sound (patch 0008)

Crytek's CrySoundSystem (sound effects, 3D sound, the music system and its
OGG/ADPCM/PCM decoders) is complete in the source; only the closed `crysound`
library it linked (FMOD 3 under another name) is missing. The port builds
CrySoundSystem unchanged in substance and supplies `crysound` itself:
`LinuxPort/src/crysound/crysound.cpp`, a software mixer on SDL2 audio that
implements the 74 functions the module uses (FMOD 3.7 API as declared in
`crysound64.h`): WAV (PCM, Microsoft ADPCM, IMA ADPCM) and Ogg Vorbis
decoding, channels with volume, pan, frequency, loops and pause, FMOD 3's 3D
distance model and panning, user streams for the music system (fed from a
thread, outside the mixer's lock) and `CS_DSP_MixBuffers`. Its decoders give
output identical to ffmpeg's on the game's files. EAX reverb and DirectX 8
effects are accepted and ignored.

Engine changes:

* `CryCommon/ISound.h`, `CrySoundSystem/StdAfx.h`: Linux uses
  `crysound64.h`, as 64-bit Windows did (pointer-sized callback data).
* `CrySoundSystem/CrySoundSystem.cpp`: `CryModuleGetMemoryInfo` exported
  with GCC's visibility attribute.
* `CrySoundSystem/OGGDecoder.cpp`: the `__rdtsc` intrinsic instead of 32-bit
  MSVC inline assembly.
* `CrySoundSystem/Sound.cpp`: `CHECK_LOADED(SetLoopPoints, )` - the macro's
  second (empty) argument, which MSVC accepted missing.

## Sound in optimised builds (patch 0009)

* `CrySoundSystem/ADPCMDecoder.cpp`: Crytek defined the decoder's member
  functions `inline` in the .cpp file, while the header calls one of them
  (`CADPCMDecoderInstance::Close`) from other files. GCC keeps no out-of-line
  copy in optimised builds, so `crysoundsystem.so` failed to load ("undefined
  symbol"). The `inline` marks are removed.

## Cutscene videos (patch 0010)

The game plays its intro logos and mission cutscenes (`Languages/Movies/`,
Bink `.bik` files) through `CUIVideoPanel`, which calls RAD's closed Bink
library. The port implements the 18 Bink functions the panel uses on FFmpeg,
which decodes Bink video and audio: `LinuxPort/src/bink/` (our own header
`fc_bink.h` in place of RAD's `bink.h`). Files are read through CryPak; the
soundtrack plays on an SDL audio device of its own.

* `CryCommon/ProjectDefines.h`: `NOT_USE_BINK_SDK` is no longer set on Linux
  (DivX stays off; the game's videos are all Bink).
* `CryGame/UIVideoPanel.cpp`, `.h`: the Bink code paths are no longer
  excluded for `LINUX`; the header includes `fc_bink.h` there.

## Physics constraints and contacts (patch 0011)

* `CryPhysics/rigidentity.cpp`: two lines indexed an array with a call that
  can reallocate that same array:
  `m_pColliderConstraints[AddCollider(pBuddy)] |= ...` (and the same with
  `m_pColliderContacts`). MSVC made the call first; C++17, which GCC follows,
  reads the array's address first, so the write went to the old, freed or
  null array. The constraint case crashed every level with a rope-hung lamp
  (`DynamicLight`, light types 2 and 3) while it loaded, for example Steam;
  the contact case silently corrupted memory in collisions. The index is now
  computed first.

## Assert messages (patch 0012)

* `CryGame/StdAfx.h`: Crytek's Linux `assert`/`ASSERT` print a failed check
  and carry on; the message now names the file and line
  (`Assert: ' 0 ' has failed (XArea.cpp:261)`), so a report can be traced.

## Widescreen and field of view (patch 0013)

The 3D view:

* `CryCommon/Cry_Camera.h`: `CCamera::GetVFovRatio()`. Crytek's vertical
  field of view was `fov * height/width`, so 16:9 showed less than 4:3
  ("Vert-"). Views wider than 4:3 now keep the 4:3 vertical view and gain
  width ("Hor+"); 4:3, 5:4 and square views (cube maps) are unchanged. Used by
  the camera's frustum and by the D3D9 projection (`DriverD3D9.cpp`
  `SetPerspective`/`SetCamera`, `D3DRenderRE.cpp`).
* `CryGame`: `cl_fov` (degrees, default 90). The scripts set absolute angles
  (`Game:SetCameraFov`: 90 degrees, or 90/zoom for scopes, 70 in vehicles);
  `CXGame::SetPlayerCameraFov` gives the local player's camera those times
  `cl_fov/90` and re-applies them when `cl_fov` changes (`Game.cpp`,
  `ScriptObjectGame.cpp`, `XPlayer.cpp`, `GameActionInput.cpp`).

The HUD and menus are laid out on an 800x600 virtual screen, which was
stretched to the window, so at 16:9 everything was a third too wide. With
`r_WidescreenHUD` (default 1) wider screens scale it by the height and centre
it:

* `IRenderer`/`CRenderer`: `ScaleCoordX` (sizes) scales uniformly; the new
  `ScalePosX` (positions) adds the centring offset; `Map2DSpanX`.
* `CD3D9Renderer::Draw2dImage`: an image covering the whole virtual width
  (backgrounds, fades, full-screen overlays) is stretched to the screen as
  before; one touching only the left or right edge (the halves of the scope
  mask) is continued to the screen edge with its outermost texture column;
  the rest keep their shape. The old body is `Draw2dImagePixels`.
* `Set2DMode(true, 800, 600)` (HUD lines, bars, radar) centres the virtual
  screen, except for the renderer's own full-screen effects
  (`m_b2DFullWidth`, `D3DRendPipeline.cpp`, `r_MeasureOverdraw`).
* Positions: `FFont.cpp` (text), `UIStatic.cpp` (3D views in menus),
  `ScriptObjectSystem.cpp` (`System:SetScissor`), `Renderer.cpp` (labels,
  shader rectangles, `RenderToViewport`).
* `UISystem.cpp`/`.h`: the menu system takes its scale and offset from the
  renderer (`UpdateVirtualScale`); clipping rectangles get the offset.
  `IngameDialog.cpp`: text width back to virtual units with the same scale.

## VSync, frame-rate cap, fullscreen (patch 0014)

* `DriverD3D9.cpp` `EnableVSync`: was empty, so `r_VSync` did nothing and
  every frame was presented at once (windowed and fullscreen). It now sets
  the present interval (`D3DPRESENT_INTERVAL_ONE` or `_IMMEDIATE`) and resets
  the device (`Reset3DEnvironment`, as a change of resolution does), between
  `EndScene` and `BeginScene`. `D3DSystem.cpp` `BuildPresentParamsFromSettings`
  sets the interval from `r_VSync` at device creation, so starting with
  `r_VSync 1` needs no reset; fullscreen had it hard-coded to immediate.
* `CrySystem`: `sys_MaxFPS` (0 = no cap, at least 10 otherwise).
  `CSystem::LimitFrameRate`, called after the frame is presented in
  `RenderEnd`, sleeps until shortly before the frame's slot ends and spins
  the rest, so the pace stays even at high rates.
* `D3DSystem.cpp`: fullscreen no longer needs `FC_FULLSCREEN=1`;
  `FC_WINDOWED=1` (or `FC_FULLSCREEN=0`) forces a window instead.

The rest needed nothing: the game clock reads a nanosecond counter
(`QueryPerformanceCounter` on `CLOCK_MONOTONIC`), no per-frame code uses the
millisecond clock, and fullscreen already picks the highest refresh rate at
the chosen resolution.

## Render distance (patch 0015)

Two settings in `Cry3DEngine/cvars.*`, each clamped to 1..8 by
`CVars::ViewDistScale()`/`FogDistScale()`:

* `e_view_dist_scale` multiplies how far objects, vegetation and lights are
  drawn (`GetMaxViewDist` in `Vegetation.cpp`, `Brush.cpp`, `LightMan.cpp`;
  entities through `C3DEngine::GetObjectsViewDistRatio`), where vegetation
  turns into sprites (`Vegetation.cpp`), the LOD distances (`Vegetation.cpp`,
  `Brush.cpp`, `GetObjectsLODRatio`), and the level's view distance: the
  camera's far plane (`C3DEngine::SetCamera`) and, while a frame is drawn,
  `m_fMaxViewDist`.
* `e_fog_dist_scale` multiplies the fog's start and end while a frame is
  drawn.

The level, its scripts and fog volumes keep setting and reading the
unscaled distances (`SetMaxViewDistance`, `SetFogEnd`, ...); `C3DEngine::Draw`
scales them for `RenderScene` and restores them afterwards, so nothing is
scaled twice. Sectors keep their objects sorted by view distance, so a
change of scale re-sorts them (`SortStaticInstancesBySize`), as loading a
level does. Scales below 1 crashed in the D3D9 render pipeline (a render
element freed while still queued, apparently when sectors beyond a shorter
view distance are unloaded), so they are not allowed.

## Radar on wide screens (patch 0016)

* `CryGame/GameRadar.cpp`: the radar made its square images taller by
  `(width/height)*0.75` to undo the HUD's horizontal stretch. With
  `r_WidescreenHUD` the HUD is no longer stretched, so the radar came out
  tall and its compass, which turns with the player's heading, turned a
  visibly non-round frame with it. The factor is now the renderer's own
  horizontal over vertical 2D scale: unchanged when the HUD is stretched,
  1 when it is not.

## Memory fixes (patch 0017)

Found running the engine under AddressSanitizer:

* `CryCommon/Stream.h` `CStream::SetBits`: when the bits straddle a byte
  boundary the loop read one byte past the source; its bits were masked off
  afterwards, so it read 0 there instead.
* `CryCommon/list2.h` `Delete`, `DeleteFastUnsorted`: shifted the elements
  with `memcpy` over overlapping ranges (undefined behaviour, and with some
  C libraries a corrupted list); now `memmove`.

## Vulkan renderer access to materials (patch 0018)

* `RenderDll/Common/Shaders/CShader.h`: `CVKRenderer` and `STexPicVK` are
  friends of `CShader`, so the native Vulkan renderer can load material
  textures through `mfLoadResourceTexture` (Crytek's shader passes load them;
  that renderer does not run Crytek's passes).

## Shader scripts in the Vulkan build (patch 0019)

* `RenderDll/Common/Shaders/ShaderCore.cpp`: the native Vulkan renderer is
  built on the NULL renderer's code (`NULL_RENDERER`), which skips loading
  `Shaders/Aliases.txt`, `Shaders/CustomAliases.txt` and the shader scripts.
  Material templates come from those scripts (`NoDraw` marks collision and
  physics proxies, which must not be drawn), so the Vulkan build
  (`XRENDERVK`) loads them too. The hardware scripts (D3D/Cg programs) stay
  off there; the D3D9 build is unchanged.

## Plant materials in the Vulkan build (patch 0020)

* `RenderDll/Common/Shaders/ShaderTemplate.cpp`: in the Vulkan build, a
  material whose template is one of the plant templates (hardware scripts,
  not loaded there) is marked `EF3_HASALPHATEST`, so the renderer cuts the
  leaves out at alpha 128 as `Plants.csl` does; the warning about the missing
  template is left out. The D3D9 build is unchanged.

## The AI (patches/ai/, optional)

The source release lacks 29 of CryAISystem's 50 files, the AI's core among
them, so the port builds a stand-in without AI characters by default. With a
copy of the complete module, `scripts/add-ai-source.sh` adds the missing files
(never replacing those already there) and applies `patches/ai/0001-ai-linux.patch`;
CMake then builds the real `cryaisystem.so`. The patch:

* fixes the letter case of `#include` names (`stdafx.h` -> `StdAfx.h`, ...);
* `CTriangulator.h`: uses WinBase.h's `POINT` (two 32-bit integers, like the
  file's own) instead of redefining it;
* `Formation.cpp`: a null pointer instead of `false` for an empty reservation
  (`false` is no longer a null pointer constant in C++11).

The AI's navigation files (`.bai`) were already made portable by Crytek for
the 64-bit Windows release (fixed-size fields); they load unchanged.
