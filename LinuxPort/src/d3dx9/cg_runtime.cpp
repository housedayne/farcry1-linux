// Linux port: the few calls into NVIDIA's Cg runtime (cg.dll, cgD3D9.dll)
// that the D3D9 renderer makes, implemented on vkd3d-shader. cgCreateProgram
// compiles the source and cgGetProgramString returns a cgc-style listing (see
// shader_compile.cpp); the rest manages nothing.
//
// vkd3d-shader cannot target pixel shader 1.x, so ps_1_x programs are
// compiled for ps_2_0, which every GPU that runs DXVK supports.
#include <d3dx9.h>
#include <cg.h>
#include <cgD3D9.h>

#include <string>
#include <stdio.h>
#include <string.h>

struct _CGcontext { int unused; };
struct _CGprogram { std::string listing; };

static CGerror g_LastError = CG_NO_ERROR;
static _CGcontext g_Context;

extern "C" {

CGcontext cgCreateContext(void) { return &g_Context; }
void cgDestroyContext(CGcontext) {}

CGerror cgGetError(void)
{
  CGerror e = g_LastError;
  g_LastError = CG_NO_ERROR;
  return e;
}

static const char *ProfileName(CGprofile p)
{
  switch (p)
  {
    case CG_PROFILE_VS_1_1: return "vs_1_1";
    case CG_PROFILE_VS_2_0: return "vs_2_0";
    case CG_PROFILE_VS_2_X: return "vs_2_0";
    case CG_PROFILE_VS_3_0: return "vs_3_0";
    case CG_PROFILE_PS_3_0: return "ps_3_0";
    default: return "ps_2_0";   // ps_1_x, ps_2_0, ps_2_x
  }
}

CGprogram cgCreateProgram(CGcontext, CGenum type, const char *program, CGprofile profile, const char *entry,
                          const char **)
{
  if (type != CG_SOURCE || !program)
  {
    g_LastError = CG_INVALID_PARAMETER_ERROR;
    return NULL;
  }
  const bool vertex = profile == CG_PROFILE_VS_1_1 || profile == CG_PROFILE_VS_2_0 || profile == CG_PROFILE_VS_2_X ||
                      profile == CG_PROFILE_VS_3_0;
  char *errors = NULL;
  char *listing = FcCompileShader(program, ProfileName(profile), entry, true, vertex, 1, &errors);
  if (!listing)
  {
    fprintf(stderr, "[cg] %s program '%s' failed to compile:\n%s\n", ProfileName(profile), entry ? entry : "main",
            errors ? errors : "");
    delete[] errors;
    g_LastError = CG_COMPILER_ERROR;
    return NULL;
  }
  _CGprogram *p = new _CGprogram;
  p->listing = listing;
  delete[] listing;
  return p;
}

void cgDestroyProgram(CGprogram program) { delete program; }

const char *cgGetProgramString(CGprogram program, CGenum)
{
  return program ? program->listing.c_str() : "";
}

HRESULT cgD3D9SetDevice(IDirect3DDevice9 *) { return D3D_OK; }
void cgD3D9EnableDebugTracing(CGbool) {}
CGprofile cgD3D9GetLatestVertexProfile(void) { return CG_PROFILE_VS_2_0; }
CGprofile cgD3D9GetLatestPixelProfile(void) { return CG_PROFILE_PS_2_0; }
char const *cgD3D9GetOptimalOptions(CGprofile) { return NULL; }

}  // extern "C"
