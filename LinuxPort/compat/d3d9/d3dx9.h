// Linux port: the parts of Microsoft's D3DX 9 helper library that Far Cry's
// D3D9 renderer uses, implemented in LinuxPort/src/d3dx9/. Same names and
// conventions as D3DX (row vectors, v * M).
#pragma once

#include <d3d9.h>
#include <math.h>
#include <string.h>

#define D3DX_PI    ((FLOAT)3.141592654f)
#define D3DXToRadian(degree) ((degree) * (D3DX_PI / 180.0f))
#define D3DXToDegree(radian) ((radian) * (180.0f / D3DX_PI))

#define D3DX_DEFAULT          ((UINT)-1)
#define D3DX_DEFAULT_NONPOW2  ((UINT)-2)
#define D3DX_FROM_FILE        ((UINT)-3)

#define D3DX_FILTER_NONE      (1 << 0)
#define D3DX_FILTER_POINT     (2 << 0)
#define D3DX_FILTER_LINEAR    (3 << 0)
#define D3DX_FILTER_TRIANGLE  (4 << 0)
#define D3DX_FILTER_BOX       (5 << 0)
#define D3DX_FILTER_MIRROR    (7 << 16)
#define D3DX_FILTER_DITHER    (1 << 19)

#define D3DXERR_INVALIDDATA   MAKE_HRESULT(1, 0x876, 2905)

// ---------------------------------------------------------------------------
// Math types

struct D3DXVECTOR2
{
  FLOAT x, y;
  D3DXVECTOR2() {}
  D3DXVECTOR2(FLOAT fx, FLOAT fy) : x(fx), y(fy) {}
  operator FLOAT*() { return &x; }
  operator const FLOAT*() const { return &x; }
  D3DXVECTOR2 operator+(const D3DXVECTOR2 &v) const { return D3DXVECTOR2(x + v.x, y + v.y); }
  D3DXVECTOR2 operator-(const D3DXVECTOR2 &v) const { return D3DXVECTOR2(x - v.x, y - v.y); }
  D3DXVECTOR2 operator*(FLOAT f) const { return D3DXVECTOR2(x * f, y * f); }
  D3DXVECTOR2 operator/(FLOAT f) const { return D3DXVECTOR2(x / f, y / f); }
  D3DXVECTOR2 &operator+=(const D3DXVECTOR2 &v) { x += v.x; y += v.y; return *this; }
  D3DXVECTOR2 &operator-=(const D3DXVECTOR2 &v) { x -= v.x; y -= v.y; return *this; }
  D3DXVECTOR2 &operator*=(FLOAT f) { x *= f; y *= f; return *this; }
  D3DXVECTOR2 &operator/=(FLOAT f) { x /= f; y /= f; return *this; }
};

struct D3DXVECTOR3 : public D3DVECTOR
{
  D3DXVECTOR3() {}
  D3DXVECTOR3(FLOAT fx, FLOAT fy, FLOAT fz) { x = fx; y = fy; z = fz; }
  D3DXVECTOR3(const D3DVECTOR &v) { x = v.x; y = v.y; z = v.z; }
  explicit D3DXVECTOR3(const FLOAT *f) { x = f[0]; y = f[1]; z = f[2]; }
  operator FLOAT*() { return &x; }
  operator const FLOAT*() const { return &x; }
  D3DXVECTOR3 &operator+=(const D3DXVECTOR3 &v) { x += v.x; y += v.y; z += v.z; return *this; }
  D3DXVECTOR3 &operator-=(const D3DXVECTOR3 &v) { x -= v.x; y -= v.y; z -= v.z; return *this; }
  D3DXVECTOR3 &operator*=(FLOAT f) { x *= f; y *= f; z *= f; return *this; }
  D3DXVECTOR3 &operator/=(FLOAT f) { x /= f; y /= f; z /= f; return *this; }
  D3DXVECTOR3 operator+() const { return *this; }
  D3DXVECTOR3 operator-() const { return D3DXVECTOR3(-x, -y, -z); }
  D3DXVECTOR3 operator+(const D3DXVECTOR3 &v) const { return D3DXVECTOR3(x + v.x, y + v.y, z + v.z); }
  D3DXVECTOR3 operator-(const D3DXVECTOR3 &v) const { return D3DXVECTOR3(x - v.x, y - v.y, z - v.z); }
  D3DXVECTOR3 operator*(FLOAT f) const { return D3DXVECTOR3(x * f, y * f, z * f); }
  D3DXVECTOR3 operator/(FLOAT f) const { return D3DXVECTOR3(x / f, y / f, z / f); }
  friend D3DXVECTOR3 operator*(FLOAT f, const D3DXVECTOR3 &v) { return D3DXVECTOR3(v.x * f, v.y * f, v.z * f); }
  bool operator==(const D3DXVECTOR3 &v) const { return x == v.x && y == v.y && z == v.z; }
  bool operator!=(const D3DXVECTOR3 &v) const { return !(*this == v); }
};

struct D3DXVECTOR4
{
  FLOAT x, y, z, w;
  D3DXVECTOR4() {}
  D3DXVECTOR4(FLOAT fx, FLOAT fy, FLOAT fz, FLOAT fw) : x(fx), y(fy), z(fz), w(fw) {}
  explicit D3DXVECTOR4(const FLOAT *f) : x(f[0]), y(f[1]), z(f[2]), w(f[3]) {}
  D3DXVECTOR4(const D3DVECTOR &v, FLOAT fw) : x(v.x), y(v.y), z(v.z), w(fw) {}
  operator FLOAT*() { return &x; }
  operator const FLOAT*() const { return &x; }
  D3DXVECTOR4 &operator+=(const D3DXVECTOR4 &v) { x += v.x; y += v.y; z += v.z; w += v.w; return *this; }
  D3DXVECTOR4 &operator-=(const D3DXVECTOR4 &v) { x -= v.x; y -= v.y; z -= v.z; w -= v.w; return *this; }
  D3DXVECTOR4 &operator*=(FLOAT f) { x *= f; y *= f; z *= f; w *= f; return *this; }
  D3DXVECTOR4 &operator/=(FLOAT f) { x /= f; y /= f; z /= f; w /= f; return *this; }
  D3DXVECTOR4 operator/(FLOAT f) const { return D3DXVECTOR4(x / f, y / f, z / f, w / f); }
  D3DXVECTOR4 operator-() const { return D3DXVECTOR4(-x, -y, -z, -w); }
  D3DXVECTOR4 operator+(const D3DXVECTOR4 &v) const { return D3DXVECTOR4(x + v.x, y + v.y, z + v.z, w + v.w); }
  D3DXVECTOR4 operator-(const D3DXVECTOR4 &v) const { return D3DXVECTOR4(x - v.x, y - v.y, z - v.z, w - v.w); }
  D3DXVECTOR4 operator*(FLOAT f) const { return D3DXVECTOR4(x * f, y * f, z * f, w * f); }
  friend D3DXVECTOR4 operator*(FLOAT f, const D3DXVECTOR4 &v) { return v * f; }
};

struct D3DXCOLOR
{
  FLOAT r, g, b, a;
  D3DXCOLOR() {}
  D3DXCOLOR(FLOAT fr, FLOAT fg, FLOAT fb, FLOAT fa) : r(fr), g(fg), b(fb), a(fa) {}
  D3DXCOLOR(DWORD argb)
  {
    const FLOAT f = 1.0f / 255.0f;
    r = f * (FLOAT)(unsigned char)(argb >> 16);
    g = f * (FLOAT)(unsigned char)(argb >> 8);
    b = f * (FLOAT)(unsigned char)(argb);
    a = f * (FLOAT)(unsigned char)(argb >> 24);
  }
  D3DXCOLOR(const D3DCOLORVALUE &c) : r(c.r), g(c.g), b(c.b), a(c.a) {}
  operator DWORD() const
  {
    auto c = [](FLOAT v) -> DWORD { return v >= 1.0f ? 0xff : v <= 0.0f ? 0x00 : (DWORD)(v * 255.0f + 0.5f); };
    return (c(a) << 24) | (c(r) << 16) | (c(g) << 8) | c(b);
  }
  operator FLOAT*() { return &r; }
  operator const FLOAT*() const { return &r; }
  operator D3DCOLORVALUE&() { return *(D3DCOLORVALUE *)&r; }
  operator const D3DCOLORVALUE&() const { return *(const D3DCOLORVALUE *)&r; }
  D3DXCOLOR &operator+=(const D3DXCOLOR &c) { r += c.r; g += c.g; b += c.b; a += c.a; return *this; }
  D3DXCOLOR &operator*=(FLOAT f) { r *= f; g *= f; b *= f; a *= f; return *this; }
  D3DXCOLOR operator+(const D3DXCOLOR &c) const { return D3DXCOLOR(r + c.r, g + c.g, b + c.b, a + c.a); }
  D3DXCOLOR operator-(const D3DXCOLOR &c) const { return D3DXCOLOR(r - c.r, g - c.g, b - c.b, a - c.a); }
  D3DXCOLOR operator*(FLOAT f) const { return D3DXCOLOR(r * f, g * f, b * f, a * f); }
  friend D3DXCOLOR operator*(FLOAT f, const D3DXCOLOR &c) { return c * f; }
};

struct D3DXMATRIX : public D3DMATRIX
{
  D3DXMATRIX() {}
  D3DXMATRIX(const FLOAT *f) { memcpy(&_11, f, sizeof(D3DMATRIX)); }
  D3DXMATRIX(const D3DMATRIX &m) { memcpy(&_11, &m, sizeof(D3DMATRIX)); }
  D3DXMATRIX(FLOAT f11, FLOAT f12, FLOAT f13, FLOAT f14,
             FLOAT f21, FLOAT f22, FLOAT f23, FLOAT f24,
             FLOAT f31, FLOAT f32, FLOAT f33, FLOAT f34,
             FLOAT f41, FLOAT f42, FLOAT f43, FLOAT f44)
  {
    _11 = f11; _12 = f12; _13 = f13; _14 = f14;
    _21 = f21; _22 = f22; _23 = f23; _24 = f24;
    _31 = f31; _32 = f32; _33 = f33; _34 = f34;
    _41 = f41; _42 = f42; _43 = f43; _44 = f44;
  }
  FLOAT &operator()(UINT row, UINT col) { return m[row][col]; }
  FLOAT operator()(UINT row, UINT col) const { return m[row][col]; }
  operator FLOAT*() { return &_11; }
  operator const FLOAT*() const { return &_11; }
  D3DXMATRIX &operator*=(const D3DXMATRIX &o);
  D3DXMATRIX operator*(const D3DXMATRIX &o) const;
  D3DXMATRIX &operator*=(FLOAT f) { for (int i = 0; i < 16; i++) (&_11)[i] *= f; return *this; }
  bool operator==(const D3DXMATRIX &o) const { return memcmp(this, &o, sizeof(D3DMATRIX)) == 0; }
  bool operator!=(const D3DXMATRIX &o) const { return !(*this == o); }
};

struct __attribute__((aligned(16))) D3DXMATRIXA16 : public D3DXMATRIX
{
  D3DXMATRIXA16() {}
  D3DXMATRIXA16(const FLOAT *f) : D3DXMATRIX(f) {}
  D3DXMATRIXA16(const D3DMATRIX &m) : D3DXMATRIX(m) {}
  D3DXMATRIXA16 &operator=(const D3DXMATRIX &m) { memcpy(&_11, &m, sizeof(D3DMATRIX)); return *this; }
};

typedef D3DXVECTOR2 *LPD3DXVECTOR2;
typedef D3DXVECTOR3 *LPD3DXVECTOR3;
typedef D3DXVECTOR4 *LPD3DXVECTOR4;
typedef D3DXMATRIX *LPD3DXMATRIX;
typedef D3DXCOLOR *LPD3DXCOLOR;

D3DXMATRIX *D3DXMatrixIdentity(D3DXMATRIX *out);
D3DXMATRIX *D3DXMatrixMultiply(D3DXMATRIX *out, const D3DXMATRIX *m1, const D3DXMATRIX *m2);
D3DXMATRIX *D3DXMatrixMultiplyTranspose(D3DXMATRIX *out, const D3DXMATRIX *m1, const D3DXMATRIX *m2);
D3DXMATRIX *D3DXMatrixTranspose(D3DXMATRIX *out, const D3DXMATRIX *m);
D3DXMATRIX *D3DXMatrixInverse(D3DXMATRIX *out, FLOAT *det, const D3DXMATRIX *m);
D3DXMATRIX *D3DXMatrixTranslation(D3DXMATRIX *out, FLOAT x, FLOAT y, FLOAT z);
D3DXMATRIX *D3DXMatrixScaling(D3DXMATRIX *out, FLOAT x, FLOAT y, FLOAT z);
D3DXMATRIX *D3DXMatrixRotationX(D3DXMATRIX *out, FLOAT angle);
D3DXMATRIX *D3DXMatrixRotationY(D3DXMATRIX *out, FLOAT angle);
D3DXMATRIX *D3DXMatrixRotationZ(D3DXMATRIX *out, FLOAT angle);
D3DXMATRIX *D3DXMatrixRotationAxis(D3DXMATRIX *out, const D3DXVECTOR3 *axis, FLOAT angle);
D3DXMATRIX *D3DXMatrixPerspectiveFovRH(D3DXMATRIX *out, FLOAT fovy, FLOAT aspect, FLOAT zn, FLOAT zf);
D3DXMATRIX *D3DXMatrixPerspectiveOffCenterRH(D3DXMATRIX *out, FLOAT l, FLOAT r, FLOAT b, FLOAT t, FLOAT zn, FLOAT zf);
D3DXMATRIX *D3DXMatrixOrthoRH(D3DXMATRIX *out, FLOAT w, FLOAT h, FLOAT zn, FLOAT zf);
D3DXMATRIX *D3DXMatrixOrthoOffCenterLH(D3DXMATRIX *out, FLOAT l, FLOAT r, FLOAT b, FLOAT t, FLOAT zn, FLOAT zf);
D3DXMATRIX *D3DXMatrixOrthoOffCenterRH(D3DXMATRIX *out, FLOAT l, FLOAT r, FLOAT b, FLOAT t, FLOAT zn, FLOAT zf);
D3DXMATRIX *D3DXMatrixLookAtRH(D3DXMATRIX *out, const D3DXVECTOR3 *eye, const D3DXVECTOR3 *at, const D3DXVECTOR3 *up);

inline FLOAT D3DXVec2Length(const D3DXVECTOR2 *v) { return sqrtf(v->x * v->x + v->y * v->y); }
inline FLOAT D3DXVec3Length(const D3DXVECTOR3 *v) { return sqrtf(v->x * v->x + v->y * v->y + v->z * v->z); }
inline FLOAT D3DXVec3Dot(const D3DXVECTOR3 *a, const D3DXVECTOR3 *b) { return a->x * b->x + a->y * b->y + a->z * b->z; }
inline D3DXVECTOR3 *D3DXVec3Cross(D3DXVECTOR3 *out, const D3DXVECTOR3 *a, const D3DXVECTOR3 *b)
{
  D3DXVECTOR3 r(a->y * b->z - a->z * b->y, a->z * b->x - a->x * b->z, a->x * b->y - a->y * b->x);
  *out = r;
  return out;
}
D3DXVECTOR3 *D3DXVec3Normalize(D3DXVECTOR3 *out, const D3DXVECTOR3 *v);
D3DXVECTOR3 *D3DXVec3Project(D3DXVECTOR3 *out, const D3DXVECTOR3 *v, const D3DVIEWPORT9 *vp,
                             const D3DXMATRIX *proj, const D3DXMATRIX *view, const D3DXMATRIX *world);
inline D3DXCOLOR *D3DXColorLerp(D3DXCOLOR *out, const D3DXCOLOR *c1, const D3DXCOLOR *c2, FLOAT s)
{
  out->r = c1->r + s * (c2->r - c1->r);
  out->g = c1->g + s * (c2->g - c1->g);
  out->b = c1->b + s * (c2->b - c1->b);
  out->a = c1->a + s * (c2->a - c1->a);
  return out;
}

// ---------------------------------------------------------------------------
// Buffers, matrix stack

struct ID3DXBuffer : public IUnknown
{
  virtual LPVOID GetBufferPointer() = 0;
  virtual DWORD GetBufferSize() = 0;
};
typedef ID3DXBuffer *LPD3DXBUFFER;
HRESULT D3DXCreateBuffer(DWORD size, LPD3DXBUFFER *buffer);

struct ID3DXMatrixStack : public IUnknown
{
  virtual HRESULT Pop() = 0;
  virtual HRESULT Push() = 0;
  virtual HRESULT LoadIdentity() = 0;
  virtual HRESULT LoadMatrix(const D3DXMATRIX *m) = 0;
  virtual HRESULT MultMatrix(const D3DXMATRIX *m) = 0;
  virtual HRESULT MultMatrixLocal(const D3DXMATRIX *m) = 0;
  virtual HRESULT RotateAxis(const D3DXVECTOR3 *v, FLOAT angle) = 0;
  virtual HRESULT RotateAxisLocal(const D3DXVECTOR3 *v, FLOAT angle) = 0;
  virtual HRESULT Scale(FLOAT x, FLOAT y, FLOAT z) = 0;
  virtual HRESULT ScaleLocal(FLOAT x, FLOAT y, FLOAT z) = 0;
  virtual HRESULT Translate(FLOAT x, FLOAT y, FLOAT z) = 0;
  virtual HRESULT TranslateLocal(FLOAT x, FLOAT y, FLOAT z) = 0;
  virtual D3DXMATRIX *GetTop() = 0;
};
typedef ID3DXMatrixStack *LPD3DXMATRIXSTACK;
HRESULT D3DXCreateMatrixStack(DWORD flags, LPD3DXMATRIXSTACK *stack);

// Not provided on Linux (debug drawing only): creation fails.
struct ID3DXLine : public IUnknown
{
  virtual HRESULT Begin() = 0;
  virtual HRESULT Draw(const D3DXVECTOR2 *v, DWORD n, D3DCOLOR c) = 0;
  virtual HRESULT End() = 0;
  virtual HRESULT SetWidth(FLOAT w) = 0;
  virtual HRESULT SetAntialias(BOOL b) = 0;
};
typedef ID3DXLine *LPD3DXLINE;
inline HRESULT D3DXCreateLine(LPDIRECT3DDEVICE9, LPD3DXLINE *line) { if (line) *line = NULL; return E_NOTIMPL; }

struct ID3DXMesh : public IUnknown
{
  virtual HRESULT DrawSubset(DWORD attribId) = 0;
};
typedef ID3DXMesh *LPD3DXMESH;
// Position + normal sphere (D3DFVF_XYZ|D3DFVF_NORMAL), as D3DX makes it.
HRESULT D3DXCreateSphere(LPDIRECT3DDEVICE9 device, FLOAT radius, UINT slices, UINT stacks, LPD3DXMESH *mesh, LPD3DXBUFFER *adj);

// ---------------------------------------------------------------------------
// Textures

typedef VOID (*LPD3DXFILL2D)(D3DXVECTOR4 *out, const D3DXVECTOR2 *texCoord, const D3DXVECTOR2 *texelSize, LPVOID data);
typedef VOID (*LPD3DXFILL3D)(D3DXVECTOR4 *out, const D3DXVECTOR3 *texCoord, const D3DXVECTOR3 *texelSize, LPVOID data);

HRESULT D3DXCheckTextureRequirements(LPDIRECT3DDEVICE9 device, UINT *width, UINT *height, UINT *mips, DWORD usage, D3DFORMAT *format, D3DPOOL pool);
HRESULT D3DXCreateTexture(LPDIRECT3DDEVICE9 device, UINT width, UINT height, UINT mips, DWORD usage, D3DFORMAT format, D3DPOOL pool, LPDIRECT3DTEXTURE9 *texture);
HRESULT D3DXCreateCubeTexture(LPDIRECT3DDEVICE9 device, UINT size, UINT mips, DWORD usage, D3DFORMAT format, D3DPOOL pool, LPDIRECT3DCUBETEXTURE9 *texture);
HRESULT D3DXCreateVolumeTexture(LPDIRECT3DDEVICE9 device, UINT width, UINT height, UINT depth, UINT mips, DWORD usage, D3DFORMAT format, D3DPOOL pool, LPDIRECT3DVOLUMETEXTURE9 *texture);
HRESULT D3DXCreateTextureFromFile(LPDIRECT3DDEVICE9 device, const char *file, LPDIRECT3DTEXTURE9 *texture);
HRESULT D3DXFilterTexture(LPDIRECT3DBASETEXTURE9 texture, const PALETTEENTRY *palette, UINT srcLevel, DWORD filter);
HRESULT D3DXFillTexture(LPDIRECT3DTEXTURE9 texture, LPD3DXFILL2D func, LPVOID data);
HRESULT D3DXFillVolumeTexture(LPDIRECT3DVOLUMETEXTURE9 texture, LPD3DXFILL3D func, LPVOID data);
HRESULT D3DXLoadSurfaceFromSurface(LPDIRECT3DSURFACE9 dst, const PALETTEENTRY *dstPalette, const RECT *dstRect,
                                   LPDIRECT3DSURFACE9 src, const PALETTEENTRY *srcPalette, const RECT *srcRect,
                                   DWORD filter, D3DCOLOR colorKey);
HRESULT D3DXLoadSurfaceFromMemory(LPDIRECT3DSURFACE9 dst, const PALETTEENTRY *dstPalette, const RECT *dstRect,
                                  LPCVOID src, D3DFORMAT srcFormat, UINT srcPitch, const PALETTEENTRY *srcPalette,
                                  const RECT *srcRect, DWORD filter, D3DCOLOR colorKey);

// ---------------------------------------------------------------------------
// Shaders. Compiled shaders on Linux come from vkd3d-shader (see
// LinuxPort/src/d3dx9/shader_compile.cpp): their listing carries the
// bytecode, which D3DXAssembleShader returns. Hand-written assembly is
// assembled where supported.

typedef struct _D3DXMACRO { const char *Name; const char *Definition; } D3DXMACRO, *LPD3DXMACRO;
typedef void *LPD3DXINCLUDE;
HRESULT D3DXAssembleShader(const char *src, UINT len, const D3DXMACRO *defines, LPD3DXINCLUDE include,
                           DWORD flags, LPD3DXBUFFER *shader, LPD3DXBUFFER *errors);

// Linux port: compiles HLSL/Cg source for a D3D9 profile ("vs_2_0", ...)
// and returns a listing in the format the renderer parses: register
// bindings as comments (fxc style, or Cg style when cgStyle is true) and the
// bytecode. Caller frees with delete[]. NULL on error;
// *errors (if given) receives the compiler messages, also delete[].
// rowMajor: matrix packing (fxc /Zpr, used for vertex programs). cgcDefine:
// value of the CGC macro the shader sources test (1 for cgc, 0 for fxc).
char *FcCompileShader(const char *source, const char *profile, const char *entry, bool cgStyle, bool rowMajor,
                      int cgcDefine, char **errors);
