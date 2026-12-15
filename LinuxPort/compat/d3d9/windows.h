// Linux port: what DXVK's D3D9 headers need from <windows.h>, built on the
// engine's own Win32 types (CryCommon/platform.h, WinBase.h) instead of
// DXVK's windows_base.h, whose definitions clash with them (HANDLE is a class
// in Crytek's Linux code). Only the D3D9 renderer includes this directory.
// COM parts follow DXVK's windows_base.h and unknwn.h (zlib licence).
#pragma once

#include <platform.h>
#include <cstdint>
#include <cstring>

#ifndef GUID_DEFINED
#define GUID_DEFINED
typedef struct GUID {
  uint32_t Data1;
  uint16_t Data2;
  uint16_t Data3;
  uint8_t  Data4[8];
} GUID;
#endif
typedef GUID UUID;
typedef GUID IID;
typedef GUID *LPGUID;
#define REFIID const IID&
#define REFGUID const GUID&
#define REFCLSID const GUID&

template <typename T> constexpr GUID __uuidof_helper();
#define __uuidof(T) __uuidof_helper<T>()
#define __uuidof_var(T) __uuidof_helper<decltype(T)>()
inline bool operator==(const GUID& a, const GUID& b) { return memcmp(&a, &b, sizeof(GUID)) == 0; }
inline bool operator!=(const GUID& a, const GUID& b) { return memcmp(&a, &b, sizeof(GUID)) != 0; }

#define DEFINE_GUID(iid, a, b, c, d, e, f, g, h, i, j, k) \
  constexpr GUID iid = {a,b,c,{d,e,f,g,h,i,j,k}};
#define DECLARE_UUIDOF_HELPER(type, a, b, c, d, e, f, g, h, i, j, k) \
  extern "C++" { template <> constexpr GUID __uuidof_helper<type>() { return GUID{a,b,c,{d,e,f,g,h,i,j,k}}; } } \
  extern "C++" { template <> constexpr GUID __uuidof_helper<type*>() { return __uuidof_helper<type>(); } } \
  extern "C++" { template <> constexpr GUID __uuidof_helper<const type*>() { return __uuidof_helper<type>(); } } \
  extern "C++" { template <> constexpr GUID __uuidof_helper<type&>() { return __uuidof_helper<type>(); } } \
  extern "C++" { template <> constexpr GUID __uuidof_helper<const type&>() { return __uuidof_helper<type>(); } }
#define __CRT_UUID_DECL(type, a, b, c, d, e, f, g, h, i, j, k) DECLARE_UUIDOF_HELPER(type, a, b, c, d, e, f, g, h, i, j, k)

typedef BOOL WINBOOL;
typedef uint64_t ULONGLONG;
#ifndef UINT32
typedef uint32_t UINT32;
#endif
typedef char TCHAR;
typedef void* HMONITOR;
typedef void* HDC;
typedef DWORD COLORREF;
typedef struct LUID { DWORD LowPart; LONG HighPart; } LUID;
#ifndef _SIZE_DEFINED_FC
#define _SIZE_DEFINED_FC
typedef struct tagSIZE { LONG cx; LONG cy; } SIZE, *PSIZE, *LPSIZE;
#endif
typedef struct PALETTEENTRY { BYTE peRed, peGreen, peBlue, peFlags; } PALETTEENTRY, *PPALETTEENTRY, *LPPALETTEENTRY;
typedef struct RGNDATAHEADER { DWORD dwSize; DWORD iType; DWORD nCount; DWORD nRgnSize; RECT rcBound; } RGNDATAHEADER;
typedef struct RGNDATA { RGNDATAHEADER rdh; char Buffer[1]; } RGNDATA, *PRGNDATA, *NPRGNDATA, *LPRGNDATA;

#ifndef STDMETHODCALLTYPE
#define STDMETHODCALLTYPE
#endif
#ifndef CONST
#define CONST const
#endif
#define CONST_VTBL const
#define interface struct
#define MIDL_INTERFACE(x) struct
#define STDMETHOD(name) virtual HRESULT name
#define STDMETHOD_(type, name) virtual type name
#define THIS_
#define THIS
#define PURE = 0
#define DECLARE_INTERFACE(x)     struct x
#define DECLARE_INTERFACE_(x, y) struct x : public y
#define DECLARE_INTERFACE_IID_(x, y, z) DECLARE_INTERFACE_(x, y)
#define BEGIN_INTERFACE
#define END_INTERFACE
#define DECLSPEC_SELECTANY
#define __MSABI_LONG(x) x
#define DUMMYUNIONNAME
#define DUMMYSTRUCTNAME
#define DUMMYUNIONNAME1
#define DUMMYUNIONNAME2
#define DUMMYUNIONNAME3
#define DUMMYUNIONNAME4
#define DUMMYUNIONNAME5
#define __C89_NAMELESS
#define __C89_NAMELESSUNIONNAME

#ifndef S_OK
#define S_OK     ((HRESULT)0)
#endif
#ifndef S_FALSE
#define S_FALSE  ((HRESULT)1)
#endif
#ifndef E_INVALIDARG
#define E_INVALIDARG  ((HRESULT)0x80070057)
#endif
#ifndef E_FAIL
#define E_FAIL        ((HRESULT)0x80004005)
#endif
#ifndef E_NOINTERFACE
#define E_NOINTERFACE ((HRESULT)0x80004002)
#endif
#ifndef E_NOTIMPL
#define E_NOTIMPL     ((HRESULT)0x80004001)
#endif
#ifndef E_OUTOFMEMORY
#define E_OUTOFMEMORY ((HRESULT)0x8007000E)
#endif
#ifndef E_POINTER
#define E_POINTER     ((HRESULT)0x80004003)
#endif
#ifndef MAKE_HRESULT
#define MAKE_HRESULT(sev,fac,code) ((HRESULT)(((unsigned long)(sev)<<31) | ((unsigned long)(fac)<<16) | ((unsigned long)(code))))
#endif
#ifndef FAILED
#define FAILED(hr) ((HRESULT)(hr) < 0)
#endif
#ifndef SUCCEEDED
#define SUCCEEDED(hr) ((HRESULT)(hr) >= 0)
#endif
#ifndef MAKEFOURCC
#define MAKEFOURCC(ch0, ch1, ch2, ch3) \
  ((DWORD)(BYTE)(ch0) | ((DWORD)(BYTE)(ch1) << 8) | ((DWORD)(BYTE)(ch2) << 16) | ((DWORD)(BYTE)(ch3) << 24))
#endif

#include "unknwn.h"

// ---------------------------------------------------------------------------
// Small Win32 helpers the D3D9 renderer uses (ANSI build).
#include <time.h>
#ifndef TEXT
#define TEXT(x) x
#endif
#ifndef _T
#define _T(x) x
#endif
inline int lstrlen(const char *s) { return s ? (int)strlen(s) : 0; }
inline char *lstrcpy(char *d, const char *s) { return strcpy(d, s); }
inline char *lstrcat(char *d, const char *s) { return strcat(d, s); }
inline char *lstrcpyn(char *d, const char *s, int n)
{
  if (n <= 0) return d;
  strncpy(d, s, n - 1);
  d[n - 1] = 0;
  return d;
}
inline BOOL InflateRect(RECT *r, int dx, int dy)
{
  if (!r) return 0;
  r->left -= dx; r->right += dx; r->top -= dy; r->bottom += dy;
  return 1;
}
inline char *_strtime(char *buf) { time_t t = time(0); strftime(buf, 9, "%H:%M:%S", localtime(&t)); return buf; }
inline char *_strdate(char *buf) { time_t t = time(0); strftime(buf, 9, "%m/%d/%y", localtime(&t)); return buf; }
// Debug hot keys of the renderer are not wired to input on Linux.
inline SHORT GetAsyncKeyState(int) { return 0; }

// ---------------------------------------------------------------------------
// Windows and messages, implemented on SDL2 (LinuxPort/src/d3dx9/user32_sdl.cpp).
// An HWND is an SDL_Window*, which is also what DXVK Native expects.
#define WS_OVERLAPPED     0x00000000L
#define WS_POPUP          0x80000000L
#define WS_VISIBLE        0x10000000L
#define WS_CAPTION        0x00C00000L
#define WS_SYSMENU        0x00080000L
#define WS_MINIMIZEBOX    0x00020000L
#define WS_EX_TOPMOST     0x00000008L
#define WS_EX_APPWINDOW   0x00040000L
#define GWL_STYLE         (-16)
#define GWL_EXSTYLE       (-20)
#define SM_CXSCREEN       0
#define SM_CYSCREEN       1
#define SM_CYCAPTION      4
#define SM_CXDLGFRAME     7
#define SM_CYDLGFRAME     8
#define SM_CXFULLSCREEN   16
#define SM_CYFULLSCREEN   17
#define HWND_TOP          ((HWND)0)
#define HWND_TOPMOST      ((HWND)-1)
#define HWND_NOTOPMOST    ((HWND)-2)
#define SWP_NOSIZE        0x0001
#define SWP_NOMOVE        0x0002
#define SWP_NOZORDER      0x0004
#define SWP_SHOWWINDOW    0x0040
#define SW_HIDE           0
#define SW_SHOW           5
#define PM_NOREMOVE       0x0000
#define PM_REMOVE         0x0001
#define WM_QUIT           0x0012

typedef struct tagMSG { HWND hwnd; UINT message; WPARAM wParam; LPARAM lParam; DWORD time; POINT pt; } MSG, *LPMSG;

HWND  GetDesktopWindow();
HWND  CreateWindowEx(DWORD exStyle, const char *className, const char *title, DWORD style, int x, int y,
                     int width, int height, HWND parent, void *menu, HINSTANCE inst, void *param);
BOOL  DestroyWindow(HWND hwnd);
BOOL  GetWindowRect(HWND hwnd, RECT *rect);
BOOL  GetClientRect(HWND hwnd, RECT *rect);
BOOL  ClientToScreen(HWND hwnd, POINT *pt);
BOOL  SetWindowPos(HWND hwnd, HWND after, int x, int y, int cx, int cy, UINT flags);
LONG  SetWindowLong(HWND hwnd, int index, LONG value);
BOOL  ShowWindow(HWND hwnd, int cmd);
BOOL  UpdateWindow(HWND hwnd);
HWND  SetFocus(HWND hwnd);
BOOL  SetForegroundWindow(HWND hwnd);
int   GetSystemMetrics(int index);
int   ShowCursor(BOOL show);
void *SetCursor(void *cursor);
BOOL  PeekMessage(MSG *msg, HWND hwnd, UINT filterMin, UINT filterMax, UINT remove);
inline BOOL TranslateMessage(const MSG *) { return FALSE; }
inline LPARAM DispatchMessage(const MSG *) { return 0; }
HDC   GetDC(HWND hwnd);
int   ReleaseDC(HWND hwnd, HDC dc);
BOOL  SetDeviceGammaRamp(HDC dc, void *ramp);
BOOL  GetDeviceGammaRamp(HDC dc, void *ramp);
bool  FcWindowCloseRequested();   // Linux port: the window's close button was pressed
// Shader cache timestamps; the cache works without them.
inline BOOL SetFileTime(HANDLE, const FILETIME *, const FILETIME *, const FILETIME *) { return TRUE; }
#define D3DDEVINFO_RESOURCEMANAGER D3DDEVINFO_D3DRESOURCEMANAGER
