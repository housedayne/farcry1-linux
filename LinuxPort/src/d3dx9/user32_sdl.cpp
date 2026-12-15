// Linux port: the Win32 window calls of the D3D9 renderer, on SDL2.
// An HWND is an SDL_Window*; DXVK Native presents into it (DXVK_WSI_DRIVER=SDL2).
// Window sizes are client sizes: the frame metrics are 0, so the renderer's
// "client size + frame" arithmetic leaves the size unchanged.
#include <d3dx9.h>
#include <SDL.h>
#include <SDL_vulkan.h>

#include <stdio.h>

static const HWND kDesktop = (HWND)(intptr_t)1;
static bool g_CloseRequested = false;

static bool VideoUp()
{
  if (SDL_WasInit(SDL_INIT_VIDEO))
    return true;
  if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0)
  {
    fprintf(stderr, "[d3d9] SDL video init failed: %s\n", SDL_GetError());
    return false;
  }
  return true;
}

static SDL_Window *Win(HWND h)
{
  return (h && h != kDesktop) ? (SDL_Window *)h : nullptr;
}

HWND GetDesktopWindow() { return kDesktop; }

int GetSystemMetrics(int index)
{
  switch (index)
  {
    case SM_CXSCREEN:
    case SM_CXFULLSCREEN:
    case SM_CYSCREEN:
    case SM_CYFULLSCREEN:
    {
      SDL_DisplayMode m;
      if (!VideoUp() || SDL_GetDesktopDisplayMode(0, &m) != 0)
        return index == SM_CXSCREEN || index == SM_CXFULLSCREEN ? 1920 : 1080;
      return index == SM_CXSCREEN || index == SM_CXFULLSCREEN ? m.w : m.h;
    }
    default:
      return 0;   // no window frame or caption: sizes are client sizes
  }
}

HWND CreateWindowEx(DWORD, const char *, const char *title, DWORD style, int x, int y, int width, int height, HWND,
                    void *, HINSTANCE, void *)
{
  if (!VideoUp())
    return NULL;
  Uint32 flags = SDL_WINDOW_VULKAN | SDL_WINDOW_ALLOW_HIGHDPI;
  flags |= (style & WS_VISIBLE) ? SDL_WINDOW_SHOWN : SDL_WINDOW_HIDDEN;
  SDL_Window *w = SDL_CreateWindow(title ? title : "Far Cry", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                   width, height, flags);
  if (!w)
    fprintf(stderr, "[d3d9] SDL_CreateWindow failed: %s\n", SDL_GetError());
  return (HWND)w;
}

BOOL DestroyWindow(HWND hwnd)
{
  if (SDL_Window *w = Win(hwnd))
    SDL_DestroyWindow(w);
  return TRUE;
}

BOOL GetClientRect(HWND hwnd, RECT *r)
{
  if (!r)
    return FALSE;
  int w = 0, h = 0;
  if (SDL_Window *win = Win(hwnd))
    SDL_GetWindowSize(win, &w, &h);
  else
  {
    w = GetSystemMetrics(SM_CXSCREEN);
    h = GetSystemMetrics(SM_CYSCREEN);
  }
  r->left = r->top = 0;
  r->right = w;
  r->bottom = h;
  return TRUE;
}

BOOL GetWindowRect(HWND hwnd, RECT *r)
{
  if (!GetClientRect(hwnd, r))
    return FALSE;
  if (SDL_Window *win = Win(hwnd))
  {
    int x = 0, y = 0;
    SDL_GetWindowPosition(win, &x, &y);
    r->left += x; r->right += x;
    r->top += y; r->bottom += y;
  }
  return TRUE;
}

BOOL ClientToScreen(HWND hwnd, POINT *pt)
{
  if (!pt)
    return FALSE;
  if (SDL_Window *win = Win(hwnd))
  {
    int x = 0, y = 0;
    SDL_GetWindowPosition(win, &x, &y);
    pt->x += x;
    pt->y += y;
  }
  return TRUE;
}

BOOL SetWindowPos(HWND hwnd, HWND, int x, int y, int cx, int cy, UINT flags)
{
  SDL_Window *win = Win(hwnd);
  if (!win)
    return FALSE;
  if (!(flags & SWP_NOSIZE) && cx > 0 && cy > 0)
    SDL_SetWindowSize(win, cx, cy);
  if (!(flags & SWP_NOMOVE))
    SDL_SetWindowPosition(win, x, y);
  if (flags & SWP_SHOWWINDOW)
    SDL_ShowWindow(win);
  return TRUE;
}

LONG SetWindowLong(HWND hwnd, int index, LONG value)
{
  // Only the style is set (fullscreen <-> windowed). DXVK switches the SDL
  // window to fullscreen itself on a fullscreen Reset; borders follow.
  if (SDL_Window *win = Win(hwnd))
    if (index == GWL_STYLE)
      SDL_SetWindowBordered(win, (value & WS_CAPTION) ? SDL_TRUE : SDL_FALSE);
  return 0;
}

BOOL ShowWindow(HWND hwnd, int cmd)
{
  if (SDL_Window *win = Win(hwnd))
  {
    if (cmd == SW_HIDE)
      SDL_HideWindow(win);
    else
      SDL_ShowWindow(win);
  }
  return TRUE;
}

BOOL UpdateWindow(HWND) { return TRUE; }

HWND SetFocus(HWND hwnd)
{
  if (SDL_Window *win = Win(hwnd))
    SDL_RaiseWindow(win);
  return hwnd;
}

BOOL SetForegroundWindow(HWND hwnd)
{
  SetFocus(hwnd);
  return TRUE;
}

int ShowCursor(BOOL show)
{
  if (SDL_WasInit(SDL_INIT_VIDEO))
    SDL_ShowCursor(show ? SDL_ENABLE : SDL_DISABLE);
  return show ? 0 : -1;
}

void *SetCursor(void *) { return NULL; }

// Window messages: SDL's window events are pumped here. Keyboard and mouse
// events stay queued for CryInput's SDL backend. A close request is kept for
// FcWindowCloseRequested() (polled by the renderer each frame).
BOOL PeekMessage(MSG *msg, HWND, UINT, UINT, UINT)
{
  if (!SDL_WasInit(SDL_INIT_VIDEO))
    return FALSE;
  SDL_PumpEvents();
  SDL_Event ev[16];
  int n;
  while ((n = SDL_PeepEvents(ev, 16, SDL_GETEVENT, SDL_FIRSTEVENT, SDL_KEYDOWN - 1)) > 0)
    for (int i = 0; i < n; i++)
      if (ev[i].type == SDL_QUIT)
        g_CloseRequested = true;
  SDL_FlushEvents(SDL_DROPFILE, SDL_USEREVENT - 1);
  if (msg)
    memset(msg, 0, sizeof(*msg));
  return FALSE;
}

bool FcWindowCloseRequested()
{
  MSG m;
  PeekMessage(&m, NULL, 0, 0, PM_REMOVE);
  bool r = g_CloseRequested;
  g_CloseRequested = false;
  return r;
}

// GDI device contexts only carry the window for the gamma ramp.
HDC GetDC(HWND hwnd) { return (HDC)hwnd; }
int ReleaseDC(HWND, HDC) { return 1; }

BOOL SetDeviceGammaRamp(HDC dc, void *ramp)
{
  SDL_Window *win = Win((HWND)dc);
  if (!win || !ramp)
    return FALSE;
  const Uint16 *r = (const Uint16 *)ramp;
  return SDL_SetWindowGammaRamp(win, r, r + 256, r + 512) == 0;
}

BOOL GetDeviceGammaRamp(HDC dc, void *ramp)
{
  SDL_Window *win = Win((HWND)dc);
  if (!win || !ramp)
    return FALSE;
  Uint16 *r = (Uint16 *)ramp;
  return SDL_GetWindowGammaRamp(win, r, r + 256, r + 512) == 0;
}
