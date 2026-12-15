// Linux port: Crytek includes "Cg/cgGL_profiles.h" but the folder is RenderDll/XRenderD3D9/CG
// (case-sensitive file systems). Forward to it; CMake adds CG/ to the include path.
#include <cgGL_profiles.h>
