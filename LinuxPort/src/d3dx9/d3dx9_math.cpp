// Linux port: D3DX 9 math used by the D3D9 renderer. Formulas as documented
// for D3DX (row vectors: v * M; translation in the 4th row).
#include <d3dx9.h>
#include <math.h>
#include <string.h>
#include <vector>

D3DXMATRIX &D3DXMATRIX::operator*=(const D3DXMATRIX &o)
{
  D3DXMatrixMultiply(this, this, &o);
  return *this;
}

D3DXMATRIX D3DXMATRIX::operator*(const D3DXMATRIX &o) const
{
  D3DXMATRIX r;
  D3DXMatrixMultiply(&r, this, &o);
  return r;
}

D3DXMATRIX *D3DXMatrixIdentity(D3DXMATRIX *out)
{
  memset(out, 0, sizeof(D3DMATRIX));
  out->_11 = out->_22 = out->_33 = out->_44 = 1.0f;
  return out;
}

D3DXMATRIX *D3DXMatrixMultiply(D3DXMATRIX *out, const D3DXMATRIX *a, const D3DXMATRIX *b)
{
  D3DXMATRIX r;
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 4; j++)
      r.m[i][j] = a->m[i][0] * b->m[0][j] + a->m[i][1] * b->m[1][j] + a->m[i][2] * b->m[2][j] + a->m[i][3] * b->m[3][j];
  *out = r;
  return out;
}

D3DXMATRIX *D3DXMatrixTranspose(D3DXMATRIX *out, const D3DXMATRIX *m)
{
  D3DXMATRIX r;
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 4; j++)
      r.m[i][j] = m->m[j][i];
  *out = r;
  return out;
}

D3DXMATRIX *D3DXMatrixMultiplyTranspose(D3DXMATRIX *out, const D3DXMATRIX *a, const D3DXMATRIX *b)
{
  D3DXMatrixMultiply(out, a, b);
  return D3DXMatrixTranspose(out, out);
}

D3DXMATRIX *D3DXMatrixInverse(D3DXMATRIX *out, FLOAT *det, const D3DXMATRIX *mat)
{
  const float *m = &mat->_11;
  float inv[16];
  inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
  inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
  inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
  inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
  inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
  inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
  inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
  inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
  inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
  inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
  inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
  inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
  inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
  inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
  inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
  inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
  float d = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
  if (det)
    *det = d;
  if (d == 0.0f)
    return NULL;
  d = 1.0f / d;
  for (int i = 0; i < 16; i++)
    (&out->_11)[i] = inv[i] * d;
  return out;
}

D3DXMATRIX *D3DXMatrixTranslation(D3DXMATRIX *out, FLOAT x, FLOAT y, FLOAT z)
{
  D3DXMatrixIdentity(out);
  out->_41 = x;
  out->_42 = y;
  out->_43 = z;
  return out;
}

D3DXMATRIX *D3DXMatrixScaling(D3DXMATRIX *out, FLOAT x, FLOAT y, FLOAT z)
{
  D3DXMatrixIdentity(out);
  out->_11 = x;
  out->_22 = y;
  out->_33 = z;
  return out;
}

D3DXMATRIX *D3DXMatrixRotationX(D3DXMATRIX *out, FLOAT a)
{
  D3DXMatrixIdentity(out);
  float c = cosf(a), s = sinf(a);
  out->_22 = c; out->_23 = s;
  out->_32 = -s; out->_33 = c;
  return out;
}

D3DXMATRIX *D3DXMatrixRotationY(D3DXMATRIX *out, FLOAT a)
{
  D3DXMatrixIdentity(out);
  float c = cosf(a), s = sinf(a);
  out->_11 = c; out->_13 = -s;
  out->_31 = s; out->_33 = c;
  return out;
}

D3DXMATRIX *D3DXMatrixRotationZ(D3DXMATRIX *out, FLOAT a)
{
  D3DXMatrixIdentity(out);
  float c = cosf(a), s = sinf(a);
  out->_11 = c; out->_12 = s;
  out->_21 = -s; out->_22 = c;
  return out;
}

D3DXMATRIX *D3DXMatrixRotationAxis(D3DXMATRIX *out, const D3DXVECTOR3 *axis, FLOAT a)
{
  D3DXVECTOR3 v;
  D3DXVec3Normalize(&v, axis);
  float c = cosf(a), s = sinf(a), t = 1.0f - c;
  D3DXMatrixIdentity(out);
  out->_11 = t * v.x * v.x + c;       out->_12 = t * v.x * v.y + s * v.z; out->_13 = t * v.x * v.z - s * v.y;
  out->_21 = t * v.x * v.y - s * v.z; out->_22 = t * v.y * v.y + c;       out->_23 = t * v.y * v.z + s * v.x;
  out->_31 = t * v.x * v.z + s * v.y; out->_32 = t * v.y * v.z - s * v.x; out->_33 = t * v.z * v.z + c;
  return out;
}

D3DXMATRIX *D3DXMatrixPerspectiveFovRH(D3DXMATRIX *out, FLOAT fovy, FLOAT aspect, FLOAT zn, FLOAT zf)
{
  float yScale = 1.0f / tanf(fovy * 0.5f);
  float xScale = yScale / aspect;
  memset(out, 0, sizeof(D3DMATRIX));
  out->_11 = xScale;
  out->_22 = yScale;
  out->_33 = zf / (zn - zf);
  out->_34 = -1.0f;
  out->_43 = zn * zf / (zn - zf);
  return out;
}

D3DXMATRIX *D3DXMatrixPerspectiveOffCenterRH(D3DXMATRIX *out, FLOAT l, FLOAT r, FLOAT b, FLOAT t, FLOAT zn, FLOAT zf)
{
  memset(out, 0, sizeof(D3DMATRIX));
  out->_11 = 2.0f * zn / (r - l);
  out->_22 = 2.0f * zn / (t - b);
  out->_31 = (l + r) / (r - l);
  out->_32 = (t + b) / (t - b);
  out->_33 = zf / (zn - zf);
  out->_34 = -1.0f;
  out->_43 = zn * zf / (zn - zf);
  return out;
}

D3DXMATRIX *D3DXMatrixOrthoRH(D3DXMATRIX *out, FLOAT w, FLOAT h, FLOAT zn, FLOAT zf)
{
  D3DXMatrixIdentity(out);
  out->_11 = 2.0f / w;
  out->_22 = 2.0f / h;
  out->_33 = 1.0f / (zn - zf);
  out->_43 = zn / (zn - zf);
  return out;
}

D3DXMATRIX *D3DXMatrixOrthoOffCenterLH(D3DXMATRIX *out, FLOAT l, FLOAT r, FLOAT b, FLOAT t, FLOAT zn, FLOAT zf)
{
  D3DXMatrixIdentity(out);
  out->_11 = 2.0f / (r - l);
  out->_22 = 2.0f / (t - b);
  out->_33 = 1.0f / (zf - zn);
  out->_41 = (l + r) / (l - r);
  out->_42 = (t + b) / (b - t);
  out->_43 = zn / (zn - zf);
  return out;
}

D3DXMATRIX *D3DXMatrixOrthoOffCenterRH(D3DXMATRIX *out, FLOAT l, FLOAT r, FLOAT b, FLOAT t, FLOAT zn, FLOAT zf)
{
  D3DXMatrixOrthoOffCenterLH(out, l, r, b, t, zn, zf);
  out->_33 = 1.0f / (zn - zf);
  return out;
}

D3DXMATRIX *D3DXMatrixLookAtRH(D3DXMATRIX *out, const D3DXVECTOR3 *eye, const D3DXVECTOR3 *at, const D3DXVECTOR3 *up)
{
  D3DXVECTOR3 zaxis = *eye - *at, xaxis, yaxis;
  D3DXVec3Normalize(&zaxis, &zaxis);
  D3DXVec3Cross(&xaxis, up, &zaxis);
  D3DXVec3Normalize(&xaxis, &xaxis);
  D3DXVec3Cross(&yaxis, &zaxis, &xaxis);
  D3DXMatrixIdentity(out);
  out->_11 = xaxis.x; out->_12 = yaxis.x; out->_13 = zaxis.x;
  out->_21 = xaxis.y; out->_22 = yaxis.y; out->_23 = zaxis.y;
  out->_31 = xaxis.z; out->_32 = yaxis.z; out->_33 = zaxis.z;
  out->_41 = -D3DXVec3Dot(&xaxis, eye);
  out->_42 = -D3DXVec3Dot(&yaxis, eye);
  out->_43 = -D3DXVec3Dot(&zaxis, eye);
  return out;
}

D3DXVECTOR3 *D3DXVec3Normalize(D3DXVECTOR3 *out, const D3DXVECTOR3 *v)
{
  float l = D3DXVec3Length(v);
  if (l == 0.0f)
    *out = D3DXVECTOR3(0, 0, 0);
  else
    *out = D3DXVECTOR3(v->x / l, v->y / l, v->z / l);
  return out;
}

D3DXVECTOR3 *D3DXVec3Project(D3DXVECTOR3 *out, const D3DXVECTOR3 *v, const D3DVIEWPORT9 *vp, const D3DXMATRIX *proj,
                             const D3DXMATRIX *view, const D3DXMATRIX *world)
{
  D3DXMATRIX m;
  D3DXMatrixIdentity(&m);
  if (world) D3DXMatrixMultiply(&m, &m, world);
  if (view) D3DXMatrixMultiply(&m, &m, view);
  if (proj) D3DXMatrixMultiply(&m, &m, proj);
  float x = v->x * m._11 + v->y * m._21 + v->z * m._31 + m._41;
  float y = v->x * m._12 + v->y * m._22 + v->z * m._32 + m._42;
  float z = v->x * m._13 + v->y * m._23 + v->z * m._33 + m._43;
  float w = v->x * m._14 + v->y * m._24 + v->z * m._34 + m._44;
  if (w != 0.0f) { x /= w; y /= w; z /= w; }
  if (vp)
  {
    x = vp->X + (1.0f + x) * vp->Width * 0.5f;
    y = vp->Y + (1.0f - y) * vp->Height * 0.5f;
    z = vp->MinZ + z * (vp->MaxZ - vp->MinZ);
  }
  *out = D3DXVECTOR3(x, y, z);
  return out;
}

// ---------------------------------------------------------------------------
// ID3DXMatrixStack. "Local" operations multiply on the left (M * top), the
// others on the right (top * M), as in D3DX.

namespace {
class CMatrixStack : public ID3DXMatrixStack
{
public:
  CMatrixStack() : m_Ref(1) { m_Stack.resize(1); D3DXMatrixIdentity(&m_Stack[0]); }
  HRESULT QueryInterface(REFIID, void **ppv) { if (ppv) *ppv = NULL; return E_NOINTERFACE; }
  ULONG AddRef() { return ++m_Ref; }
  ULONG Release() { ULONG r = --m_Ref; if (!r) delete this; return r; }
  HRESULT Pop() { if (m_Stack.size() > 1) m_Stack.pop_back(); return D3D_OK; }
  HRESULT Push() { m_Stack.push_back(m_Stack.back()); return D3D_OK; }
  HRESULT LoadIdentity() { D3DXMatrixIdentity(&m_Stack.back()); return D3D_OK; }
  HRESULT LoadMatrix(const D3DXMATRIX *m) { m_Stack.back() = *m; return D3D_OK; }
  HRESULT MultMatrix(const D3DXMATRIX *m) { D3DXMatrixMultiply(&m_Stack.back(), &m_Stack.back(), m); return D3D_OK; }
  HRESULT MultMatrixLocal(const D3DXMATRIX *m) { D3DXMatrixMultiply(&m_Stack.back(), m, &m_Stack.back()); return D3D_OK; }
  HRESULT RotateAxis(const D3DXVECTOR3 *v, FLOAT a) { D3DXMATRIX r; D3DXMatrixRotationAxis(&r, v, a); return MultMatrix(&r); }
  HRESULT RotateAxisLocal(const D3DXVECTOR3 *v, FLOAT a) { D3DXMATRIX r; D3DXMatrixRotationAxis(&r, v, a); return MultMatrixLocal(&r); }
  HRESULT Scale(FLOAT x, FLOAT y, FLOAT z) { D3DXMATRIX r; D3DXMatrixScaling(&r, x, y, z); return MultMatrix(&r); }
  HRESULT ScaleLocal(FLOAT x, FLOAT y, FLOAT z) { D3DXMATRIX r; D3DXMatrixScaling(&r, x, y, z); return MultMatrixLocal(&r); }
  HRESULT Translate(FLOAT x, FLOAT y, FLOAT z) { D3DXMATRIX r; D3DXMatrixTranslation(&r, x, y, z); return MultMatrix(&r); }
  HRESULT TranslateLocal(FLOAT x, FLOAT y, FLOAT z) { D3DXMATRIX r; D3DXMatrixTranslation(&r, x, y, z); return MultMatrixLocal(&r); }
  D3DXMATRIX *GetTop() { return &m_Stack.back(); }
private:
  ULONG m_Ref;
  std::vector<D3DXMATRIXA16> m_Stack;
};
}  // namespace

HRESULT D3DXCreateMatrixStack(DWORD, LPD3DXMATRIXSTACK *stack)
{
  if (!stack)
    return D3DERR_INVALIDCALL;
  *stack = new CMatrixStack;
  return D3D_OK;
}
