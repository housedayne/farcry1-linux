// Linux port: D3DXCreateSphere for the D3D9 renderer (debug sphere drawing).
// Our own implementation; position + normal vertices, 16-bit indices.
#include <windows.h>
#include <d3d9.h>
#include <d3dx9.h>
#include <math.h>
#include <vector>

namespace {

struct SphereVertex { float x, y, z, nx, ny, nz; };

class CSphereMesh : public ID3DXMesh
{
public:
  CSphereMesh(IDirect3DDevice9 *dev, IDirect3DVertexBuffer9 *vb, IDirect3DIndexBuffer9 *ib, UINT nv, UINT nt)
    : m_ref(1), m_dev(dev), m_vb(vb), m_ib(ib), m_nVerts(nv), m_nTris(nt) { m_dev->AddRef(); }
  virtual ~CSphereMesh() { m_vb->Release(); m_ib->Release(); m_dev->Release(); }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void **out) { if (out) *out = NULL; return E_NOINTERFACE; }
  ULONG STDMETHODCALLTYPE AddRef() { return ++m_ref; }
  ULONG STDMETHODCALLTYPE Release() { ULONG r = --m_ref; if (!r) delete this; return r; }

  HRESULT DrawSubset(DWORD attribId)
  {
    if (attribId != 0) return S_OK;
    m_dev->SetFVF(D3DFVF_XYZ | D3DFVF_NORMAL);
    m_dev->SetStreamSource(0, m_vb, 0, sizeof(SphereVertex));
    m_dev->SetIndices(m_ib);
    return m_dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, m_nVerts, 0, m_nTris);
  }

private:
  ULONG m_ref;
  IDirect3DDevice9 *m_dev;
  IDirect3DVertexBuffer9 *m_vb;
  IDirect3DIndexBuffer9 *m_ib;
  UINT m_nVerts, m_nTris;
};

} // namespace

HRESULT D3DXCreateSphere(LPDIRECT3DDEVICE9 device, FLOAT radius, UINT slices, UINT stacks, LPD3DXMESH *mesh, LPD3DXBUFFER *adj)
{
  if (adj) *adj = NULL;
  if (!mesh) return D3DERR_INVALIDCALL;
  *mesh = NULL;
  if (!device || radius < 0.0f || slices < 2 || stacks < 2) return D3DERR_INVALIDCALL;

  // Rings of (slices+1) vertices from pole to pole (seam duplicated).
  std::vector<SphereVertex> v;
  for (UINT i = 0; i <= stacks; i++)
  {
    float phi = (float)M_PI * i / stacks;
    for (UINT j = 0; j <= slices; j++)
    {
      float th = 2.0f * (float)M_PI * j / slices;
      SphereVertex s;
      s.nx = sinf(phi) * cosf(th); s.ny = sinf(phi) * sinf(th); s.nz = cosf(phi);
      s.x = s.nx * radius; s.y = s.ny * radius; s.z = s.nz * radius;
      v.push_back(s);
    }
  }
  std::vector<WORD> idx;
  for (UINT i = 0; i < stacks; i++)
    for (UINT j = 0; j < slices; j++)
    {
      WORD a = (WORD)(i * (slices + 1) + j), b = (WORD)(a + slices + 1);
      if (i != 0)          { idx.push_back(a); idx.push_back(b); idx.push_back((WORD)(a + 1)); }
      if (i != stacks - 1) { idx.push_back((WORD)(a + 1)); idx.push_back(b); idx.push_back((WORD)(b + 1)); }
    }
  if (v.size() > 65535) return D3DERR_INVALIDCALL;

  IDirect3DVertexBuffer9 *vb = NULL;
  IDirect3DIndexBuffer9 *ib = NULL;
  HRESULT hr = device->CreateVertexBuffer((UINT)(v.size() * sizeof(SphereVertex)), D3DUSAGE_WRITEONLY, D3DFVF_XYZ | D3DFVF_NORMAL, D3DPOOL_MANAGED, &vb, NULL);
  if (FAILED(hr)) return hr;
  hr = device->CreateIndexBuffer((UINT)(idx.size() * sizeof(WORD)), D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &ib, NULL);
  if (FAILED(hr)) { vb->Release(); return hr; }
  void *p;
  if (SUCCEEDED(vb->Lock(0, 0, &p, 0))) { memcpy(p, &v[0], v.size() * sizeof(SphereVertex)); vb->Unlock(); }
  if (SUCCEEDED(ib->Lock(0, 0, &p, 0))) { memcpy(p, &idx[0], idx.size() * sizeof(WORD)); ib->Unlock(); }
  *mesh = new CSphereMesh(device, vb, ib, (UINT)v.size(), (UINT)(idx.size() / 3));
  return S_OK;
}
