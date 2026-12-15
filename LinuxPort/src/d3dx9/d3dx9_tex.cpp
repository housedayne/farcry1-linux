// Linux port: D3DX 9 texture helpers used by the D3D9 renderer: creation
// with D3DX defaults, procedural fills, mipmap filtering and surface copies
// with format conversion. Box/point filtering only; the renderer uses these
// for lookup tables, render-target copies and system-memory uploads.
#include <d3dx9.h>
#include <dxerr9.h>
#include <math.h>
#include <string.h>
#include <vector>
#include <algorithm>

namespace {

// ---------------------------------------------------------------------------
// Pixel formats

bool IsBlockCompressed(D3DFORMAT f)
{
  return f == D3DFMT_DXT1 || f == D3DFMT_DXT2 || f == D3DFMT_DXT3 || f == D3DFMT_DXT4 || f == D3DFMT_DXT5;
}

int BytesPerPixel(D3DFORMAT f)
{
  switch (f)
  {
    case D3DFMT_A8: case D3DFMT_L8: case D3DFMT_P8: return 1;
    case D3DFMT_R5G6B5: case D3DFMT_X1R5G5B5: case D3DFMT_A1R5G5B5: case D3DFMT_A4R4G4B4: case D3DFMT_X4R4G4B4:
    case D3DFMT_A8L8: case D3DFMT_V8U8: case D3DFMT_R16F: case D3DFMT_L16: case D3DFMT_D16:
      return 2;
    case D3DFMT_R8G8B8: return 3;
    case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8: case D3DFMT_A8B8G8R8: case D3DFMT_X8B8G8R8: case D3DFMT_Q8W8V8U8:
    case D3DFMT_G16R16: case D3DFMT_G16R16F: case D3DFMT_R32F: case D3DFMT_A2R10G10B10: case D3DFMT_A2B10G10R10:
    case D3DFMT_V16U16: case D3DFMT_X8L8V8U8:
      return 4;
    case D3DFMT_A16B16G16R16: case D3DFMT_A16B16G16R16F: case D3DFMT_G32R32F: return 8;
    case D3DFMT_A32B32G32R32F: return 16;
    default: return 0;
  }
}

float HalfToFloat(uint16_t h)
{
  uint32_t s = (h >> 15) & 1, e = (h >> 10) & 31, m = h & 1023, r;
  if (e == 0)
  {
    if (m == 0) r = s << 31;
    else { e = 127 - 14; while (!(m & 1024)) { m <<= 1; e--; } m &= 1023; r = (s << 31) | (e << 23) | (m << 13); }
  }
  else if (e == 31) r = (s << 31) | 0x7f800000 | (m << 13);
  else r = (s << 31) | ((e + 112) << 23) | (m << 13);
  float f;
  memcpy(&f, &r, 4);
  return f;
}

uint16_t FloatToHalf(float f)
{
  uint32_t x;
  memcpy(&x, &f, 4);
  uint32_t s = (x >> 16) & 0x8000;
  int e = (int)((x >> 23) & 255) - 112;
  uint32_t m = x & 0x7fffff;
  if (e <= 0) return (uint16_t)s;
  if (e >= 31) return (uint16_t)(s | 0x7c00);
  return (uint16_t)(s | (e << 10) | (m >> 13));
}

inline float U8(uint32_t v) { return (float)(v & 255) / 255.0f; }
inline uint32_t ToU(float v, float scale) { v = v < 0 ? 0 : (v > 1 ? 1 : v); return (uint32_t)(v * scale + 0.5f); }
inline float S8(uint32_t v) { int8_t s = (int8_t)(v & 255); return s < -127 ? -1.0f : s / 127.0f; }
inline uint32_t ToS8(float v) { v = v < -1 ? -1 : (v > 1 ? 1 : v); return (uint32_t)(uint8_t)(int8_t)lrintf(v * 127.0f); }

// RGBA in [0,1] (signed formats: [-1,1], float formats: as stored).
bool Decode(D3DFORMAT f, const unsigned char *p, float c[4])
{
  uint32_t v = 0;
  switch (f)
  {
    case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8:
      memcpy(&v, p, 4);
      c[0] = U8(v >> 16); c[1] = U8(v >> 8); c[2] = U8(v); c[3] = f == D3DFMT_A8R8G8B8 ? U8(v >> 24) : 1.0f;
      return true;
    case D3DFMT_A8B8G8R8: case D3DFMT_X8B8G8R8:
      memcpy(&v, p, 4);
      c[0] = U8(v); c[1] = U8(v >> 8); c[2] = U8(v >> 16); c[3] = f == D3DFMT_A8B8G8R8 ? U8(v >> 24) : 1.0f;
      return true;
    case D3DFMT_R8G8B8:
      c[0] = U8(p[2]); c[1] = U8(p[1]); c[2] = U8(p[0]); c[3] = 1.0f;
      return true;
    case D3DFMT_R5G6B5:
      memcpy(&v, p, 2);
      c[0] = ((v >> 11) & 31) / 31.0f; c[1] = ((v >> 5) & 63) / 63.0f; c[2] = (v & 31) / 31.0f; c[3] = 1.0f;
      return true;
    case D3DFMT_X1R5G5B5: case D3DFMT_A1R5G5B5:
      memcpy(&v, p, 2);
      c[0] = ((v >> 10) & 31) / 31.0f; c[1] = ((v >> 5) & 31) / 31.0f; c[2] = (v & 31) / 31.0f;
      c[3] = f == D3DFMT_A1R5G5B5 ? (float)((v >> 15) & 1) : 1.0f;
      return true;
    case D3DFMT_A4R4G4B4: case D3DFMT_X4R4G4B4:
      memcpy(&v, p, 2);
      c[0] = ((v >> 8) & 15) / 15.0f; c[1] = ((v >> 4) & 15) / 15.0f; c[2] = (v & 15) / 15.0f;
      c[3] = f == D3DFMT_A4R4G4B4 ? ((v >> 12) & 15) / 15.0f : 1.0f;
      return true;
    case D3DFMT_A8: c[0] = c[1] = c[2] = 0.0f; c[3] = U8(p[0]); return true;
    case D3DFMT_L8: c[0] = c[1] = c[2] = U8(p[0]); c[3] = 1.0f; return true;
    case D3DFMT_A8L8: c[0] = c[1] = c[2] = U8(p[0]); c[3] = U8(p[1]); return true;
    case D3DFMT_V8U8: c[0] = S8(p[0]); c[1] = S8(p[1]); c[2] = 0.0f; c[3] = 1.0f; return true;
    case D3DFMT_Q8W8V8U8: c[0] = S8(p[0]); c[1] = S8(p[1]); c[2] = S8(p[2]); c[3] = S8(p[3]); return true;
    case D3DFMT_G16R16:
      memcpy(&v, p, 4);
      c[0] = (v & 0xffff) / 65535.0f; c[1] = (v >> 16) / 65535.0f; c[2] = 0.0f; c[3] = 1.0f;
      return true;
    case D3DFMT_A16B16G16R16:
    {
      const uint16_t *s = (const uint16_t *)p;
      for (int i = 0; i < 4; i++) c[i] = s[i] / 65535.0f;
      return true;
    }
    case D3DFMT_R16F: c[0] = HalfToFloat(*(const uint16_t *)p); c[1] = c[2] = 0.0f; c[3] = 1.0f; return true;
    case D3DFMT_G16R16F:
      c[0] = HalfToFloat(((const uint16_t *)p)[0]); c[1] = HalfToFloat(((const uint16_t *)p)[1]); c[2] = 0.0f; c[3] = 1.0f;
      return true;
    case D3DFMT_A16B16G16R16F: for (int i = 0; i < 4; i++) c[i] = HalfToFloat(((const uint16_t *)p)[i]); return true;
    case D3DFMT_R32F: memcpy(c, p, 4); c[1] = c[2] = 0.0f; c[3] = 1.0f; return true;
    case D3DFMT_G32R32F: memcpy(c, p, 8); c[2] = 0.0f; c[3] = 1.0f; return true;
    case D3DFMT_A32B32G32R32F: memcpy(c, p, 16); return true;
    default: return false;
  }
}

bool Encode(D3DFORMAT f, unsigned char *p, const float c[4])
{
  uint32_t v;
  switch (f)
  {
    case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8:
      v = (ToU(f == D3DFMT_A8R8G8B8 ? c[3] : 1.0f, 255) << 24) | (ToU(c[0], 255) << 16) | (ToU(c[1], 255) << 8) | ToU(c[2], 255);
      memcpy(p, &v, 4);
      return true;
    case D3DFMT_A8B8G8R8: case D3DFMT_X8B8G8R8:
      v = (ToU(f == D3DFMT_A8B8G8R8 ? c[3] : 1.0f, 255) << 24) | (ToU(c[2], 255) << 16) | (ToU(c[1], 255) << 8) | ToU(c[0], 255);
      memcpy(p, &v, 4);
      return true;
    case D3DFMT_R8G8B8: p[2] = (unsigned char)ToU(c[0], 255); p[1] = (unsigned char)ToU(c[1], 255); p[0] = (unsigned char)ToU(c[2], 255); return true;
    case D3DFMT_R5G6B5: v = (ToU(c[0], 31) << 11) | (ToU(c[1], 63) << 5) | ToU(c[2], 31); memcpy(p, &v, 2); return true;
    case D3DFMT_X1R5G5B5: case D3DFMT_A1R5G5B5:
      v = ((f == D3DFMT_A1R5G5B5 ? (c[3] >= 0.5f ? 1u : 0u) : 1u) << 15) | (ToU(c[0], 31) << 10) | (ToU(c[1], 31) << 5) | ToU(c[2], 31);
      memcpy(p, &v, 2);
      return true;
    case D3DFMT_A4R4G4B4: case D3DFMT_X4R4G4B4:
      v = (ToU(f == D3DFMT_A4R4G4B4 ? c[3] : 1.0f, 15) << 12) | (ToU(c[0], 15) << 8) | (ToU(c[1], 15) << 4) | ToU(c[2], 15);
      memcpy(p, &v, 2);
      return true;
    case D3DFMT_A8: p[0] = (unsigned char)ToU(c[3], 255); return true;
    case D3DFMT_L8: p[0] = (unsigned char)ToU(c[0], 255); return true;
    case D3DFMT_A8L8: p[0] = (unsigned char)ToU(c[0], 255); p[1] = (unsigned char)ToU(c[3], 255); return true;
    case D3DFMT_V8U8: p[0] = (unsigned char)ToS8(c[0]); p[1] = (unsigned char)ToS8(c[1]); return true;
    case D3DFMT_Q8W8V8U8: for (int i = 0; i < 4; i++) p[i] = (unsigned char)ToS8(c[i]); return true;
    case D3DFMT_G16R16: v = ToU(c[0], 65535) | (ToU(c[1], 65535) << 16); memcpy(p, &v, 4); return true;
    case D3DFMT_A16B16G16R16: for (int i = 0; i < 4; i++) ((uint16_t *)p)[i] = (uint16_t)ToU(c[i], 65535); return true;
    case D3DFMT_R16F: *(uint16_t *)p = FloatToHalf(c[0]); return true;
    case D3DFMT_G16R16F: ((uint16_t *)p)[0] = FloatToHalf(c[0]); ((uint16_t *)p)[1] = FloatToHalf(c[1]); return true;
    case D3DFMT_A16B16G16R16F: for (int i = 0; i < 4; i++) ((uint16_t *)p)[i] = FloatToHalf(c[i]); return true;
    case D3DFMT_R32F: memcpy(p, c, 4); return true;
    case D3DFMT_G32R32F: memcpy(p, c, 8); return true;
    case D3DFMT_A32B32G32R32F: memcpy(p, c, 16); return true;
    default: return false;
  }
}

UINT FullMipCount(UINT w, UINT h, UINT d = 1)
{
  UINT m = std::max(std::max(w, h), d), n = 1;
  while (m > 1) { m >>= 1; n++; }
  return n;
}

// A CPU view of a rectangle of pixels.
struct Image
{
  unsigned char *bits = nullptr;
  int pitch = 0;
  int width = 0, height = 0;
  D3DFORMAT format = D3DFMT_UNKNOWN;
};

// Copies src into dst (both CPU views), converting formats and scaling with
// point sampling (or a box filter when halving).
HRESULT CopyPixels(const Image &dst, const Image &src, DWORD filter)
{
  if (dst.format == src.format && dst.width == src.width && dst.height == src.height)
  {
    int rows = dst.height, rowBytes;
    if (IsBlockCompressed(dst.format))
    {
      rows = (dst.height + 3) / 4;
      rowBytes = ((dst.width + 3) / 4) * (dst.format == D3DFMT_DXT1 ? 8 : 16);
    }
    else
      rowBytes = dst.width * BytesPerPixel(dst.format);
    if (!rowBytes)
      return E_NOTIMPL;
    for (int y = 0; y < rows; y++)
      memcpy(dst.bits + y * dst.pitch, src.bits + y * src.pitch, rowBytes);
    return D3D_OK;
  }
  int sbpp = BytesPerPixel(src.format), dbpp = BytesPerPixel(dst.format);
  if (!sbpp || !dbpp || IsBlockCompressed(src.format) || IsBlockCompressed(dst.format))
    return E_NOTIMPL;
  const bool box = (filter & 0xff) != D3DX_FILTER_POINT && (filter & 0xff) != D3DX_FILTER_NONE &&
                   src.width == dst.width * 2 && src.height == dst.height * 2;
  float c[4], t[4];
  for (int y = 0; y < dst.height; y++)
    for (int x = 0; x < dst.width; x++)
    {
      if (box)
      {
        c[0] = c[1] = c[2] = c[3] = 0.0f;
        for (int k = 0; k < 4; k++)
        {
          int sx = x * 2 + (k & 1), sy = y * 2 + (k >> 1);
          Decode(src.format, src.bits + sy * src.pitch + sx * sbpp, t);
          for (int i = 0; i < 4; i++) c[i] += t[i] * 0.25f;
        }
      }
      else
      {
        int sx = (int)((x + 0.5f) * src.width / dst.width), sy = (int)((y + 0.5f) * src.height / dst.height);
        sx = std::min(sx, src.width - 1);
        sy = std::min(sy, src.height - 1);
        if (!Decode(src.format, src.bits + sy * src.pitch + sx * sbpp, c))
          return E_NOTIMPL;
      }
      if (!Encode(dst.format, dst.bits + y * dst.pitch + x * dbpp, c))
        return E_NOTIMPL;
    }
  return D3D_OK;
}

RECT FullRect(const D3DSURFACE_DESC &d)
{
  RECT r = {0, 0, (LONG)d.Width, (LONG)d.Height};
  return r;
}

// Locks a surface for CPU access. Surfaces the CPU cannot lock (render
// targets, default-pool textures) are read through, or written through, a
// system-memory copy; Unlock() writes that copy back.
class SurfaceAccess
{
public:
  SurfaceAccess(IDirect3DSurface9 *s, bool write) : m_Surf(s), m_Write(write) {}
  ~SurfaceAccess() { Unlock(); }

  HRESULT Lock(const RECT *rect, Image &img)
  {
    D3DSURFACE_DESC d;
    HRESULT hr = m_Surf->GetDesc(&d);
    if (FAILED(hr))
      return hr;
    RECT r = rect ? *rect : FullRect(d);
    img.format = d.Format;
    img.width = r.right - r.left;
    img.height = r.bottom - r.top;
    D3DLOCKED_RECT lr;
    hr = m_Surf->LockRect(&lr, rect, m_Write ? 0 : D3DLOCK_READONLY);
    if (SUCCEEDED(hr))
    {
      m_Locked = m_Surf;
      img.bits = (unsigned char *)lr.pBits;
      img.pitch = lr.Pitch;
      return D3D_OK;
    }
    // Not lockable: go through system memory.
    IDirect3DDevice9 *dev = NULL;
    m_Surf->GetDevice(&dev);
    if (!dev)
      return hr;
    hr = dev->CreateOffscreenPlainSurface(d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM, &m_Staging, NULL);
    if (SUCCEEDED(hr) && (!m_Write || rect))
      hr = (d.Usage & D3DUSAGE_RENDERTARGET) ? dev->GetRenderTargetData(m_Surf, m_Staging) : D3DERR_INVALIDCALL;
    if (SUCCEEDED(hr) || (m_Staging && m_Write && !rect))
      hr = m_Staging->LockRect(&lr, rect, 0);
    dev->Release();
    if (FAILED(hr))
      return hr;
    m_Locked = m_Staging;
    img.bits = (unsigned char *)lr.pBits;
    img.pitch = lr.Pitch;
    return D3D_OK;
  }

  void Unlock()
  {
    if (m_Locked)
    {
      m_Locked->UnlockRect();
      if (m_Locked == m_Staging && m_Write)
      {
        IDirect3DDevice9 *dev = NULL;
        m_Surf->GetDevice(&dev);
        if (dev)
        {
          dev->UpdateSurface(m_Staging, NULL, m_Surf, NULL);
          dev->Release();
        }
      }
      m_Locked = nullptr;
    }
    if (m_Staging)
    {
      m_Staging->Release();
      m_Staging = nullptr;
    }
  }

private:
  IDirect3DSurface9 *m_Surf;
  bool m_Write;
  IDirect3DSurface9 *m_Locked = nullptr;
  IDirect3DSurface9 *m_Staging = nullptr;
};

void ResolveDefaults(UINT &w, UINT &h, UINT &mips)
{
  if (w == D3DX_DEFAULT || w == 0) w = (h != D3DX_DEFAULT && h) ? h : 256;
  if (h == D3DX_DEFAULT || h == 0) h = w;
  if (mips == D3DX_DEFAULT) mips = 0;
}

HRESULT FilterSurfaceChain(std::vector<IDirect3DSurface9 *> &levels, DWORD filter)
{
  HRESULT result = D3D_OK;
  for (size_t i = 1; i < levels.size(); i++)
  {
    SurfaceAccess src(levels[i - 1], false), dst(levels[i], true);
    Image si, di;
    if (FAILED(src.Lock(NULL, si)) || FAILED(dst.Lock(NULL, di)))
    {
      result = D3DERR_INVALIDCALL;
      continue;
    }
    if (FAILED(CopyPixels(di, si, filter == D3DX_DEFAULT ? D3DX_FILTER_BOX : filter)))
      result = E_NOTIMPL;
  }
  for (auto *s : levels)
    s->Release();
  levels.clear();
  return result;
}

}  // namespace

// ---------------------------------------------------------------------------

HRESULT D3DXCheckTextureRequirements(LPDIRECT3DDEVICE9, UINT *width, UINT *height, UINT *mips, DWORD, D3DFORMAT *, D3DPOOL)
{
  UINT w = width ? *width : D3DX_DEFAULT, h = height ? *height : D3DX_DEFAULT, m = mips ? *mips : D3DX_DEFAULT;
  ResolveDefaults(w, h, m);
  if (width) *width = w;
  if (height) *height = h;
  if (mips) *mips = m ? std::min(m, FullMipCount(w, h)) : FullMipCount(w, h);
  return D3D_OK;
}

HRESULT D3DXCreateTexture(LPDIRECT3DDEVICE9 dev, UINT w, UINT h, UINT mips, DWORD usage, D3DFORMAT fmt, D3DPOOL pool,
                          LPDIRECT3DTEXTURE9 *tex)
{
  if (!dev || !tex)
    return D3DERR_INVALIDCALL;
  ResolveDefaults(w, h, mips);
  return dev->CreateTexture(w, h, mips, usage, fmt, pool, tex, NULL);
}

HRESULT D3DXCreateCubeTexture(LPDIRECT3DDEVICE9 dev, UINT size, UINT mips, DWORD usage, D3DFORMAT fmt, D3DPOOL pool,
                              LPDIRECT3DCUBETEXTURE9 *tex)
{
  if (!dev || !tex)
    return D3DERR_INVALIDCALL;
  if (size == D3DX_DEFAULT || !size) size = 256;
  if (mips == D3DX_DEFAULT) mips = 0;
  return dev->CreateCubeTexture(size, mips, usage, fmt, pool, tex, NULL);
}

HRESULT D3DXCreateVolumeTexture(LPDIRECT3DDEVICE9 dev, UINT w, UINT h, UINT d, UINT mips, DWORD usage, D3DFORMAT fmt,
                                D3DPOOL pool, LPDIRECT3DVOLUMETEXTURE9 *tex)
{
  if (!dev || !tex)
    return D3DERR_INVALIDCALL;
  ResolveDefaults(w, h, mips);
  if (d == D3DX_DEFAULT || !d) d = 1;
  return dev->CreateVolumeTexture(w, h, d, mips, usage, fmt, pool, tex, NULL);
}

HRESULT D3DXCreateTextureFromFile(LPDIRECT3DDEVICE9, const char *, LPDIRECT3DTEXTURE9 *tex)
{
  if (tex)
    *tex = NULL;
  return E_NOTIMPL;   // not used by the game (editor/debug path)
}

HRESULT D3DXFillTexture(LPDIRECT3DTEXTURE9 tex, LPD3DXFILL2D func, LPVOID data)
{
  if (!tex || !func)
    return D3DERR_INVALIDCALL;
  for (DWORD l = 0; l < tex->GetLevelCount(); l++)
  {
    IDirect3DSurface9 *s = NULL;
    if (FAILED(tex->GetSurfaceLevel(l, &s)))
      return D3DERR_INVALIDCALL;
    {
      SurfaceAccess acc(s, true);
      Image img;
      HRESULT hr = acc.Lock(NULL, img);
      if (FAILED(hr))
      {
        s->Release();
        return hr;
      }
      int bpp = BytesPerPixel(img.format);
      D3DXVECTOR2 size(1.0f / img.width, 1.0f / img.height);
      for (int y = 0; y < img.height; y++)
        for (int x = 0; x < img.width; x++)
        {
          D3DXVECTOR2 tc((x + 0.5f) * size.x, (y + 0.5f) * size.y);
          D3DXVECTOR4 v(0, 0, 0, 0);
          func(&v, &tc, &size, data);
          if (!bpp || !Encode(img.format, img.bits + y * img.pitch + x * bpp, &v.x))
          {
            s->Release();
            return E_NOTIMPL;
          }
        }
    }
    s->Release();
  }
  return D3D_OK;
}

HRESULT D3DXFillVolumeTexture(LPDIRECT3DVOLUMETEXTURE9 tex, LPD3DXFILL3D func, LPVOID data)
{
  if (!tex || !func)
    return D3DERR_INVALIDCALL;
  for (DWORD l = 0; l < tex->GetLevelCount(); l++)
  {
    D3DVOLUME_DESC d;
    tex->GetLevelDesc(l, &d);
    D3DLOCKED_BOX box;
    if (FAILED(tex->LockBox(l, &box, NULL, 0)))
      return D3DERR_INVALIDCALL;
    int bpp = BytesPerPixel(d.Format);
    D3DXVECTOR3 size(1.0f / d.Width, 1.0f / d.Height, 1.0f / d.Depth);
    for (UINT z = 0; z < d.Depth; z++)
      for (UINT y = 0; y < d.Height; y++)
        for (UINT x = 0; x < d.Width; x++)
        {
          D3DXVECTOR3 tc((x + 0.5f) * size.x, (y + 0.5f) * size.y, (z + 0.5f) * size.z);
          D3DXVECTOR4 v(0, 0, 0, 0);
          func(&v, &tc, &size, data);
          unsigned char *p = (unsigned char *)box.pBits + z * box.SlicePitch + y * box.RowPitch + x * bpp;
          if (!bpp || !Encode(d.Format, p, &v.x))
          {
            tex->UnlockBox(l);
            return E_NOTIMPL;
          }
        }
    tex->UnlockBox(l);
  }
  return D3D_OK;
}

HRESULT D3DXFilterTexture(LPDIRECT3DBASETEXTURE9 base, const PALETTEENTRY *, UINT srcLevel, DWORD filter)
{
  if (!base)
    return D3DERR_INVALIDCALL;
  if (srcLevel == D3DX_DEFAULT)
    srcLevel = 0;
  if (base->GetType() == D3DRTYPE_TEXTURE)
  {
    IDirect3DTexture9 *tex = (IDirect3DTexture9 *)base;
    D3DSURFACE_DESC d;
    tex->GetLevelDesc(0, &d);
    if (IsBlockCompressed(d.Format))
      return D3D_OK;   // compressed textures arrive with their mip chain
    std::vector<IDirect3DSurface9 *> levels;
    for (DWORD l = srcLevel; l < tex->GetLevelCount(); l++)
    {
      IDirect3DSurface9 *s = NULL;
      if (SUCCEEDED(tex->GetSurfaceLevel(l, &s)))
        levels.push_back(s);
    }
    return FilterSurfaceChain(levels, filter);
  }
  if (base->GetType() == D3DRTYPE_CUBETEXTURE)
  {
    IDirect3DCubeTexture9 *tex = (IDirect3DCubeTexture9 *)base;
    D3DSURFACE_DESC d;
    tex->GetLevelDesc(0, &d);
    if (IsBlockCompressed(d.Format))
      return D3D_OK;
    HRESULT r = D3D_OK;
    for (int f = 0; f < 6; f++)
    {
      std::vector<IDirect3DSurface9 *> levels;
      for (DWORD l = srcLevel; l < tex->GetLevelCount(); l++)
      {
        IDirect3DSurface9 *s = NULL;
        if (SUCCEEDED(tex->GetCubeMapSurface((D3DCUBEMAP_FACES)f, l, &s)))
          levels.push_back(s);
      }
      HRESULT hr = FilterSurfaceChain(levels, filter);
      if (FAILED(hr))
        r = hr;
    }
    return r;
  }
  return D3D_OK;   // volume textures: the renderer fills every level itself
}

HRESULT D3DXLoadSurfaceFromSurface(LPDIRECT3DSURFACE9 dst, const PALETTEENTRY *, const RECT *dstRect, LPDIRECT3DSURFACE9 src,
                                   const PALETTEENTRY *, const RECT *srcRect, DWORD filter, D3DCOLOR)
{
  if (!dst || !src)
    return D3DERR_INVALIDCALL;
  // GPU-side copy when both are GPU surfaces of a kind StretchRect handles.
  D3DSURFACE_DESC sd, dd;
  src->GetDesc(&sd);
  dst->GetDesc(&dd);
  if (sd.Pool == D3DPOOL_DEFAULT && dd.Pool == D3DPOOL_DEFAULT && (dd.Usage & D3DUSAGE_RENDERTARGET))
  {
    IDirect3DDevice9 *dev = NULL;
    dst->GetDevice(&dev);
    if (dev)
    {
      HRESULT hr = dev->StretchRect(src, srcRect, dst, dstRect,
                                    (filter & 0xff) == D3DX_FILTER_POINT ? D3DTEXF_POINT : D3DTEXF_LINEAR);
      dev->Release();
      if (SUCCEEDED(hr))
        return hr;
    }
  }
  SurfaceAccess sa(src, false), da(dst, true);
  Image si, di;
  HRESULT hr = sa.Lock(srcRect, si);
  if (FAILED(hr))
    return hr;
  hr = da.Lock(dstRect, di);
  if (FAILED(hr))
    return hr;
  return CopyPixels(di, si, filter);
}

HRESULT D3DXLoadSurfaceFromMemory(LPDIRECT3DSURFACE9 dst, const PALETTEENTRY *, const RECT *dstRect, LPCVOID src,
                                  D3DFORMAT srcFormat, UINT srcPitch, const PALETTEENTRY *, const RECT *srcRect,
                                  DWORD filter, D3DCOLOR)
{
  if (!dst || !src || !srcRect)
    return D3DERR_INVALIDCALL;
  Image si;
  si.format = srcFormat;
  si.width = srcRect->right - srcRect->left;
  si.height = srcRect->bottom - srcRect->top;
  si.pitch = (int)srcPitch;
  int bpp = BytesPerPixel(srcFormat);
  if (IsBlockCompressed(srcFormat))
    si.bits = (unsigned char *)src + (srcRect->top / 4) * srcPitch + (srcRect->left / 4) * (srcFormat == D3DFMT_DXT1 ? 8 : 16);
  else
    si.bits = (unsigned char *)src + srcRect->top * srcPitch + srcRect->left * bpp;
  SurfaceAccess da(dst, true);
  Image di;
  HRESULT hr = da.Lock(dstRect, di);
  if (FAILED(hr))
    return hr;
  return CopyPixels(di, si, filter);
}

// ---------------------------------------------------------------------------
// dxerr9: error names for the renderer's log messages.
const char *DXGetErrorString9A(HRESULT hr)
{
  switch (hr)
  {
    case D3D_OK: return "D3D_OK";
    case D3DERR_INVALIDCALL: return "D3DERR_INVALIDCALL";
    case D3DERR_NOTAVAILABLE: return "D3DERR_NOTAVAILABLE";
    case D3DERR_OUTOFVIDEOMEMORY: return "D3DERR_OUTOFVIDEOMEMORY";
    case D3DERR_DEVICELOST: return "D3DERR_DEVICELOST";
    case D3DERR_DEVICENOTRESET: return "D3DERR_DEVICENOTRESET";
    case D3DERR_NOTFOUND: return "D3DERR_NOTFOUND";
    case D3DERR_MOREDATA: return "D3DERR_MOREDATA";
    case D3DERR_WASSTILLDRAWING: return "D3DERR_WASSTILLDRAWING";
    case D3DERR_DRIVERINTERNALERROR: return "D3DERR_DRIVERINTERNALERROR";
    case E_OUTOFMEMORY: return "E_OUTOFMEMORY";
    case E_NOTIMPL: return "E_NOTIMPL";
    case E_FAIL: return "E_FAIL";
    default: return "unknown error";
  }
}
