// Linux port: Crytek includes "Cg/cgD3D8.h" but the folder is RenderDll/XRenderD3D9/CG
// (case-sensitive file systems). Forward to it; CMake adds CG/ to the include path.
#include <cgD3D8.h>
