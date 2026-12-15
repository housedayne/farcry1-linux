// IUnknown as in DXVK's unknwn.h (zlib licence), C++ only.
#pragma once
#include "windows.h"

struct IUnknown
{
  virtual HRESULT QueryInterface(REFIID riid, void** ppvObject) = 0;
  template<class Q>
  HRESULT QueryInterface(Q **pp) { return QueryInterface(__uuidof(Q), (void **)pp); }
  virtual ULONG AddRef() = 0;
  virtual ULONG Release() = 0;
};
typedef IUnknown *LPUNKNOWN;
DEFINE_GUID(IID_IUnknown, 0x00000000,0x0000,0x0000,0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46)
DECLARE_UUIDOF_HELPER(IUnknown, 0x00000000,0x0000,0x0000,0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46)
