// Far Cry Linux port: DirectInput 8 keyboard and mouse on SDL2.
// See LinuxPort/compat/include/dinput.h for what is provided and why.
//
// Built into cryinput.so. SDL events are taken from SDL's queue each time a
// device is read: key events for the keyboard, motion/button/wheel events for
// the mouse. Window events stay in the queue for the renderer.
#include "StdAfx.h"
#include <dinput.h>

#include <SDL.h>

#include <ctype.h>
#include <deque>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

const GUID GUID_SysKeyboard = { 0x6F1D2B61, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
const GUID GUID_SysMouse    = { 0x6F1D2B60, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
const GUID IID_IDirectInput8 = { 0xBF798031, 0x483A, 0x4DA2, { 0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00 } };
const DIDATAFORMAT c_dfDIKeyboard = { 1 };
const DIDATAFORMAT c_dfDIMouse2 = { 2 };

namespace
{
//////////////////////////////////////////////////////////////////////////
// Scan code tables: DirectInput (PC set 1) <-> SDL (USB HID)
//////////////////////////////////////////////////////////////////////////
struct ScanPair { SDL_Scancode sdl; unsigned char dik; };
const ScanPair kScanPairs[] = {
	{ SDL_SCANCODE_ESCAPE, DIK_ESCAPE }, { SDL_SCANCODE_1, DIK_1 }, { SDL_SCANCODE_2, DIK_2 }, { SDL_SCANCODE_3, DIK_3 },
	{ SDL_SCANCODE_4, DIK_4 }, { SDL_SCANCODE_5, DIK_5 }, { SDL_SCANCODE_6, DIK_6 }, { SDL_SCANCODE_7, DIK_7 },
	{ SDL_SCANCODE_8, DIK_8 }, { SDL_SCANCODE_9, DIK_9 }, { SDL_SCANCODE_0, DIK_0 }, { SDL_SCANCODE_MINUS, DIK_MINUS },
	{ SDL_SCANCODE_EQUALS, DIK_EQUALS }, { SDL_SCANCODE_BACKSPACE, DIK_BACK }, { SDL_SCANCODE_TAB, DIK_TAB },
	{ SDL_SCANCODE_Q, DIK_Q }, { SDL_SCANCODE_W, DIK_W }, { SDL_SCANCODE_E, DIK_E }, { SDL_SCANCODE_R, DIK_R },
	{ SDL_SCANCODE_T, DIK_T }, { SDL_SCANCODE_Y, DIK_Y }, { SDL_SCANCODE_U, DIK_U }, { SDL_SCANCODE_I, DIK_I },
	{ SDL_SCANCODE_O, DIK_O }, { SDL_SCANCODE_P, DIK_P }, { SDL_SCANCODE_LEFTBRACKET, DIK_LBRACKET },
	{ SDL_SCANCODE_RIGHTBRACKET, DIK_RBRACKET }, { SDL_SCANCODE_RETURN, DIK_RETURN }, { SDL_SCANCODE_LCTRL, DIK_LCONTROL },
	{ SDL_SCANCODE_A, DIK_A }, { SDL_SCANCODE_S, DIK_S }, { SDL_SCANCODE_D, DIK_D }, { SDL_SCANCODE_F, DIK_F },
	{ SDL_SCANCODE_G, DIK_G }, { SDL_SCANCODE_H, DIK_H }, { SDL_SCANCODE_J, DIK_J }, { SDL_SCANCODE_K, DIK_K },
	{ SDL_SCANCODE_L, DIK_L }, { SDL_SCANCODE_SEMICOLON, DIK_SEMICOLON }, { SDL_SCANCODE_APOSTROPHE, DIK_APOSTROPHE },
	{ SDL_SCANCODE_GRAVE, DIK_GRAVE }, { SDL_SCANCODE_LSHIFT, DIK_LSHIFT }, { SDL_SCANCODE_BACKSLASH, DIK_BACKSLASH },
	{ SDL_SCANCODE_Z, DIK_Z }, { SDL_SCANCODE_X, DIK_X }, { SDL_SCANCODE_C, DIK_C }, { SDL_SCANCODE_V, DIK_V },
	{ SDL_SCANCODE_B, DIK_B }, { SDL_SCANCODE_N, DIK_N }, { SDL_SCANCODE_M, DIK_M }, { SDL_SCANCODE_COMMA, DIK_COMMA },
	{ SDL_SCANCODE_PERIOD, DIK_PERIOD }, { SDL_SCANCODE_SLASH, DIK_SLASH }, { SDL_SCANCODE_RSHIFT, DIK_RSHIFT },
	{ SDL_SCANCODE_KP_MULTIPLY, DIK_MULTIPLY }, { SDL_SCANCODE_LALT, DIK_LMENU }, { SDL_SCANCODE_SPACE, DIK_SPACE },
	{ SDL_SCANCODE_CAPSLOCK, DIK_CAPITAL }, { SDL_SCANCODE_F1, DIK_F1 }, { SDL_SCANCODE_F2, DIK_F2 },
	{ SDL_SCANCODE_F3, DIK_F3 }, { SDL_SCANCODE_F4, DIK_F4 }, { SDL_SCANCODE_F5, DIK_F5 }, { SDL_SCANCODE_F6, DIK_F6 },
	{ SDL_SCANCODE_F7, DIK_F7 }, { SDL_SCANCODE_F8, DIK_F8 }, { SDL_SCANCODE_F9, DIK_F9 }, { SDL_SCANCODE_F10, DIK_F10 },
	{ SDL_SCANCODE_NUMLOCKCLEAR, DIK_NUMLOCK }, { SDL_SCANCODE_SCROLLLOCK, DIK_SCROLL }, { SDL_SCANCODE_KP_7, DIK_NUMPAD7 },
	{ SDL_SCANCODE_KP_8, DIK_NUMPAD8 }, { SDL_SCANCODE_KP_9, DIK_NUMPAD9 }, { SDL_SCANCODE_KP_MINUS, DIK_SUBTRACT },
	{ SDL_SCANCODE_KP_4, DIK_NUMPAD4 }, { SDL_SCANCODE_KP_5, DIK_NUMPAD5 }, { SDL_SCANCODE_KP_6, DIK_NUMPAD6 },
	{ SDL_SCANCODE_KP_PLUS, DIK_ADD }, { SDL_SCANCODE_KP_1, DIK_NUMPAD1 }, { SDL_SCANCODE_KP_2, DIK_NUMPAD2 },
	{ SDL_SCANCODE_KP_3, DIK_NUMPAD3 }, { SDL_SCANCODE_KP_0, DIK_NUMPAD0 }, { SDL_SCANCODE_KP_PERIOD, DIK_DECIMAL },
	{ SDL_SCANCODE_NONUSBACKSLASH, DIK_OEM_102 }, { SDL_SCANCODE_F11, DIK_F11 }, { SDL_SCANCODE_F12, DIK_F12 },
	{ SDL_SCANCODE_F13, DIK_F13 }, { SDL_SCANCODE_F14, DIK_F14 }, { SDL_SCANCODE_F15, DIK_F15 },
	{ SDL_SCANCODE_INTERNATIONAL2, DIK_KANA }, { SDL_SCANCODE_INTERNATIONAL1, DIK_ABNT_C1 },
	{ SDL_SCANCODE_INTERNATIONAL4, DIK_CONVERT }, { SDL_SCANCODE_INTERNATIONAL5, DIK_NOCONVERT },
	{ SDL_SCANCODE_INTERNATIONAL3, DIK_YEN }, { SDL_SCANCODE_KP_EQUALS, DIK_NUMPADEQUALS },
	{ SDL_SCANCODE_AUDIOPREV, DIK_PREVTRACK }, { SDL_SCANCODE_AUDIONEXT, DIK_NEXTTRACK },
	{ SDL_SCANCODE_KP_ENTER, DIK_NUMPADENTER }, { SDL_SCANCODE_RCTRL, DIK_RCONTROL }, { SDL_SCANCODE_MUTE, DIK_MUTE },
	{ SDL_SCANCODE_CALCULATOR, DIK_CALCULATOR }, { SDL_SCANCODE_AUDIOPLAY, DIK_PLAYPAUSE },
	{ SDL_SCANCODE_AUDIOSTOP, DIK_MEDIASTOP }, { SDL_SCANCODE_VOLUMEDOWN, DIK_VOLUMEDOWN },
	{ SDL_SCANCODE_VOLUMEUP, DIK_VOLUMEUP }, { SDL_SCANCODE_AC_HOME, DIK_WEBHOME }, { SDL_SCANCODE_KP_COMMA, DIK_NUMPADCOMMA },
	{ SDL_SCANCODE_KP_DIVIDE, DIK_DIVIDE }, { SDL_SCANCODE_PRINTSCREEN, DIK_SYSRQ }, { SDL_SCANCODE_RALT, DIK_RMENU },
	{ SDL_SCANCODE_PAUSE, DIK_PAUSE }, { SDL_SCANCODE_HOME, DIK_HOME }, { SDL_SCANCODE_UP, DIK_UP },
	{ SDL_SCANCODE_PAGEUP, DIK_PRIOR }, { SDL_SCANCODE_LEFT, DIK_LEFT }, { SDL_SCANCODE_RIGHT, DIK_RIGHT },
	{ SDL_SCANCODE_END, DIK_END }, { SDL_SCANCODE_DOWN, DIK_DOWN }, { SDL_SCANCODE_PAGEDOWN, DIK_NEXT },
	{ SDL_SCANCODE_INSERT, DIK_INSERT }, { SDL_SCANCODE_DELETE, DIK_DELETE }, { SDL_SCANCODE_LGUI, DIK_LWIN },
	{ SDL_SCANCODE_RGUI, DIK_RWIN }, { SDL_SCANCODE_APPLICATION, DIK_APPS }, { SDL_SCANCODE_POWER, DIK_POWER },
	{ SDL_SCANCODE_SLEEP, DIK_SLEEP }, { SDL_SCANCODE_AC_SEARCH, DIK_WEBSEARCH },
	{ SDL_SCANCODE_AC_BOOKMARKS, DIK_WEBFAVORITES }, { SDL_SCANCODE_AC_REFRESH, DIK_WEBREFRESH },
	{ SDL_SCANCODE_AC_STOP, DIK_WEBSTOP }, { SDL_SCANCODE_AC_FORWARD, DIK_WEBFORWARD },
	{ SDL_SCANCODE_AC_BACK, DIK_WEBBACK }, { SDL_SCANCODE_COMPUTER, DIK_MYCOMPUTER }, { SDL_SCANCODE_MAIL, DIK_MAIL },
	{ SDL_SCANCODE_MEDIASELECT, DIK_MEDIASELECT },
};

unsigned char g_sdlToDik[SDL_NUM_SCANCODES];
SDL_Scancode g_dikToSdl[256];

void InitScanTables()
{
	static bool done = false;
	if (done) return;
	for (size_t i = 0; i < sizeof(kScanPairs) / sizeof(kScanPairs[0]); ++i)
	{
		g_sdlToDik[kScanPairs[i].sdl] = kScanPairs[i].dik;
		g_dikToSdl[kScanPairs[i].dik] = kScanPairs[i].sdl;
	}
	done = true;
}

//////////////////////////////////////////////////////////////////////////
// Event queues, filled from SDL's queue whenever a device is read
//////////////////////////////////////////////////////////////////////////
std::deque<DIDEVICEOBJECTDATA> g_keyEvents;
std::deque<DIDEVICEOBJECTDATA> g_mouseEvents;
LONG g_mouseAccum[3];   // x, y, wheel since the last GetDeviceState
DWORD g_sequence = 0;

void Push(std::deque<DIDEVICEOBJECTDATA>& q, DWORD ofs, DWORD data, Uint32 time)
{
	DIDEVICEOBJECTDATA d;
	memset(&d, 0, sizeof(d));
	d.dwOfs = ofs; d.dwData = data; d.dwTimeStamp = time; d.dwSequence = ++g_sequence;
	q.push_back(d);
	if (q.size() > 1024) q.pop_front();   // nobody reading: keep memory bounded
}

int MouseButtonOffset(Uint8 sdlButton)
{
	switch (sdlButton)
	{
	case SDL_BUTTON_LEFT:   return DIMOFS_BUTTON0;
	case SDL_BUTTON_RIGHT:  return DIMOFS_BUTTON1;
	case SDL_BUTTON_MIDDLE: return DIMOFS_BUTTON2;
	case SDL_BUTTON_X1:     return DIMOFS_BUTTON3;
	case SDL_BUTTON_X2:     return DIMOFS_BUTTON4;
	default:                return -1;
	}
}

//////////////////////////////////////////////////////////////////////////
// Gamepad. Far Cry on PC never supported one (CryInput's gamepad branches are
// stubs); here an SDL game controller drives the default keyboard and mouse
// controls, so it works everywhere the keyboard does (game, vehicles,
// console) and follows nothing but the default layout:
//   left stick WASD, right stick mouse look, RT/LT mouse1/mouse2 (fire,
//   zoom), A space (jump), B left ctrl (crouch), X r (reload), Y f (use),
//   LB g (grenade), RB wheel up (next weapon), L3 left shift (sprint),
//   R3 v (prone), d-pad x/h/q/e (fire mode, grenade type, lean), Start
//   escape (menu), Back tab (scores).
// FC_PAD_LOOK_SPEED (default 900) is the look speed in mouse counts per
// second at full deflection; FC_PAD=0 turns the gamepad off.
//////////////////////////////////////////////////////////////////////////
SDL_GameController* g_pad = NULL;
unsigned char g_padKeys[256];       // DIK -> 0x80 while held by the pad
bool g_padMouse[2];                 // mouse1, mouse2
float g_padLookSpeed = 900.0f;
float g_padFrac[2];
Uint32 g_padLastTicks = 0;
bool g_padEnabled = true;
bool g_padInit = false;

void PadOpen()
{
	if (!g_padInit)
	{
		g_padInit = true;
		const char* e = getenv("FC_PAD");
		g_padEnabled = !(e && e[0] == '0');
		if (const char* sp = getenv("FC_PAD_LOOK_SPEED")) g_padLookSpeed = (float)atof(sp);
		if (g_padEnabled) SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER);
	}
	if (!g_padEnabled || g_pad) return;
	for (int i = 0; i < SDL_NumJoysticks(); ++i)
		if (SDL_IsGameController(i) && (g_pad = SDL_GameControllerOpen(i)) != NULL)
		{
			fprintf(stderr, "Gamepad: %s\n", SDL_GameControllerName(g_pad));
			break;
		}
}

float PadAxis(SDL_GameControllerAxis a)
{
	return SDL_GameControllerGetAxis(g_pad, a) / 32767.0f;
}

void PadSetKey(unsigned char dik, bool down, Uint32 t)
{
	unsigned char v = down ? 0x80 : 0;
	if (g_padKeys[dik] == v) return;
	g_padKeys[dik] = v;
	Push(g_keyEvents, dik, v, t);
}

void PadSetMouse(int i, bool down, Uint32 t)
{
	if (g_padMouse[i] == down) return;
	g_padMouse[i] = down;
	Push(g_mouseEvents, i == 0 ? DIMOFS_BUTTON0 : DIMOFS_BUTTON1, down ? 0x80 : 0, t);
}

void PadUpdate()
{
	PadOpen();
	if (g_pad && !SDL_GameControllerGetAttached(g_pad))
	{
		SDL_GameControllerClose(g_pad);
		g_pad = NULL;
		Uint32 t = SDL_GetTicks();
		for (int k = 0; k < 256; ++k) if (g_padKeys[k]) PadSetKey((unsigned char)k, false, t);
		PadSetMouse(0, false, t);
		PadSetMouse(1, false, t);
	}
	if (!g_pad) return;
	Uint32 t = SDL_GetTicks();
	float dt = g_padLastTicks ? (t - g_padLastTicks) / 1000.0f : 0.0f;
	g_padLastTicks = t;
	if (dt > 0.1f) dt = 0.1f;

	const float kMove = 0.45f, kDead = 0.15f, kTrigger = 0.3f;
	float lx = PadAxis(SDL_CONTROLLER_AXIS_LEFTX), ly = PadAxis(SDL_CONTROLLER_AXIS_LEFTY);
	PadSetKey(DIK_W, ly < -kMove, t);
	PadSetKey(DIK_S, ly > kMove, t);
	PadSetKey(DIK_A, lx < -kMove, t);
	PadSetKey(DIK_D, lx > kMove, t);

	struct { SDL_GameControllerButton b; unsigned char dik; } const map[] = {
		{SDL_CONTROLLER_BUTTON_A, DIK_SPACE}, {SDL_CONTROLLER_BUTTON_B, DIK_LCONTROL},
		{SDL_CONTROLLER_BUTTON_X, DIK_R}, {SDL_CONTROLLER_BUTTON_Y, DIK_F},
		{SDL_CONTROLLER_BUTTON_LEFTSHOULDER, DIK_G},
		{SDL_CONTROLLER_BUTTON_LEFTSTICK, DIK_LSHIFT}, {SDL_CONTROLLER_BUTTON_RIGHTSTICK, DIK_V},
		{SDL_CONTROLLER_BUTTON_DPAD_UP, DIK_X}, {SDL_CONTROLLER_BUTTON_DPAD_DOWN, DIK_H},
		{SDL_CONTROLLER_BUTTON_DPAD_LEFT, DIK_Q}, {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, DIK_E},
		{SDL_CONTROLLER_BUTTON_START, DIK_ESCAPE}, {SDL_CONTROLLER_BUTTON_BACK, DIK_TAB},
	};
	for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); ++i)
		PadSetKey(map[i].dik, SDL_GameControllerGetButton(g_pad, map[i].b) != 0, t);

	PadSetMouse(0, PadAxis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > kTrigger, t);
	PadSetMouse(1, PadAxis(SDL_CONTROLLER_AXIS_TRIGGERLEFT) > kTrigger, t);

	// RB: one wheel notch per press (next weapon).
	static bool rb = false;
	bool rbNow = SDL_GameControllerGetButton(g_pad, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) != 0;
	if (rbNow && !rb) { Push(g_mouseEvents, DIMOFS_Z, (DWORD)120, t); g_mouseAccum[2] += 120; }
	rb = rbNow;

	// Right stick: mouse look, squared response for fine aiming.
	float rx = PadAxis(SDL_CONTROLLER_AXIS_RIGHTX), ry = PadAxis(SDL_CONTROLLER_AXIS_RIGHTY);
	float v[2] = {rx, ry};
	for (int a = 0; a < 2; ++a)
	{
		float m = fabsf(v[a]);
		if (m < kDead) { g_padFrac[a] = 0; continue; }
		m = (m - kDead) / (1.0f - kDead);
		g_padFrac[a] += (v[a] < 0 ? -1.0f : 1.0f) * m * m * g_padLookSpeed * dt;
		LONG d = (LONG)g_padFrac[a];
		if (!d) continue;
		g_padFrac[a] -= (float)d;
		Push(g_mouseEvents, a == 0 ? DIMOFS_X : DIMOFS_Y, (DWORD)d, t);
		g_mouseAccum[a] += d;
	}
}

void PumpEvents()
{
	if (!SDL_WasInit(SDL_INIT_VIDEO))
		return;
	SDL_PumpEvents();
	SDL_Event ev[64];
	int n;
	while ((n = SDL_PeepEvents(ev, 64, SDL_GETEVENT, SDL_KEYDOWN, SDL_KEYUP)) > 0)
		for (int i = 0; i < n; ++i)
		{
			if (ev[i].key.repeat)
				continue;   // DirectInput reports changes only
			unsigned char dik = g_sdlToDik[ev[i].key.keysym.scancode];
			if (dik)
				Push(g_keyEvents, dik, ev[i].type == SDL_KEYDOWN ? 0x80 : 0, ev[i].key.timestamp);
		}
	// Text input events are not used (CryInput builds characters itself).
	SDL_FlushEvents(SDL_TEXTEDITING, SDL_TEXTINPUT);
	while ((n = SDL_PeepEvents(ev, 64, SDL_GETEVENT, SDL_MOUSEMOTION, SDL_MOUSEWHEEL)) > 0)
		for (int i = 0; i < n; ++i)
		{
			switch (ev[i].type)
			{
			case SDL_MOUSEMOTION:
				if (ev[i].motion.xrel) { Push(g_mouseEvents, DIMOFS_X, (DWORD)ev[i].motion.xrel, ev[i].motion.timestamp); g_mouseAccum[0] += ev[i].motion.xrel; }
				if (ev[i].motion.yrel) { Push(g_mouseEvents, DIMOFS_Y, (DWORD)ev[i].motion.yrel, ev[i].motion.timestamp); g_mouseAccum[1] += ev[i].motion.yrel; }
				break;
			case SDL_MOUSEBUTTONDOWN:
			case SDL_MOUSEBUTTONUP:
			{
				int ofs = MouseButtonOffset(ev[i].button.button);
				if (ofs >= 0)
					Push(g_mouseEvents, ofs, ev[i].type == SDL_MOUSEBUTTONDOWN ? 0x80 : 0, ev[i].button.timestamp);
				break;
			}
			case SDL_MOUSEWHEEL:
			{
				LONG z = ev[i].wheel.y * 120;   // WHEEL_DELTA per notch, as DirectInput reports
				if (ev[i].wheel.direction == SDL_MOUSEWHEEL_FLIPPED) z = -z;
				if (z) { Push(g_mouseEvents, DIMOFS_Z, (DWORD)z, ev[i].wheel.timestamp); g_mouseAccum[2] += z; }
				break;
			}
			}
		}	// Controller events are not used: the pad is read by polling.
	SDL_FlushEvents(SDL_CONTROLLERAXISMOTION, SDL_CONTROLLERSENSORUPDATE);
	PadUpdate();
}

//////////////////////////////////////////////////////////////////////////
// Devices
//////////////////////////////////////////////////////////////////////////
class CDevice : public IDirectInputDevice8
{
public:
	explicit CDevice(bool keyboard) : m_keyboard(keyboard), m_acquired(false), m_exclusive(false), m_bufferSize(0) {}

	HRESULT SetDataFormat(LPCDIDATAFORMAT format)
	{
		if (!format) return DIERR_INVALIDPARAM;
		return (format->nFormat == (m_keyboard ? 1 : 2)) ? DI_OK : DIERR_INVALIDPARAM;
	}
	HRESULT SetCooperativeLevel(HWND, DWORD flags)
	{
		m_exclusive = (flags & DISCL_EXCLUSIVE) != 0;
		if (m_acquired) ApplyMouseMode();
		return DI_OK;
	}
	HRESULT SetProperty(REFGUID prop, LPCDIPROPHEADER header)
	{
		if (&prop == &DIPROP_BUFFERSIZE && header)
			m_bufferSize = ((const DIPROPDWORD*)header)->dwData;
		return DI_OK;   // axis mode: deltas are always relative
	}
	HRESULT Acquire()
	{
		m_acquired = true;
		ApplyMouseMode();
		return DI_OK;
	}
	HRESULT Unacquire()
	{
		m_acquired = false;
		ApplyMouseMode();
		return DI_OK;
	}
	HRESULT GetDeviceState(DWORD size, void* data)
	{
		if (!data) return DIERR_INVALIDPARAM;
		if (!m_acquired) return DIERR_NOTACQUIRED;
		PumpEvents();
		if (m_keyboard)
		{
			if (size < 256) return DIERR_INVALIDPARAM;
			unsigned char* keys = (unsigned char*)data;
			memset(keys, 0, size);
			int numKeys = 0;
			const Uint8* state = SDL_WasInit(SDL_INIT_VIDEO) ? SDL_GetKeyboardState(&numKeys) : NULL;
			for (int dik = 0; state && dik < 256; ++dik)
				if (g_dikToSdl[dik] && g_dikToSdl[dik] < numKeys && state[g_dikToSdl[dik]])
					keys[dik] = 0x80;
			for (int dik = 0; dik < 256; ++dik)
				keys[dik] |= g_padKeys[dik];
			g_keyEvents.clear();
		}
		else
		{
			if (size < sizeof(DIMOUSESTATE2)) return DIERR_INVALIDPARAM;
			DIMOUSESTATE2* s = (DIMOUSESTATE2*)data;
			memset(s, 0, sizeof(*s));
			s->lX = g_mouseAccum[0]; s->lY = g_mouseAccum[1]; s->lZ = g_mouseAccum[2];
			g_mouseAccum[0] = g_mouseAccum[1] = g_mouseAccum[2] = 0;
			Uint32 b = SDL_WasInit(SDL_INIT_VIDEO) ? SDL_GetMouseState(NULL, NULL) : 0;
			s->rgbButtons[0] = ((b & SDL_BUTTON_LMASK) || g_padMouse[0]) ? 0x80 : 0;
			s->rgbButtons[1] = ((b & SDL_BUTTON_RMASK) || g_padMouse[1]) ? 0x80 : 0;
			s->rgbButtons[2] = (b & SDL_BUTTON_MMASK) ? 0x80 : 0;
			s->rgbButtons[3] = (b & SDL_BUTTON_X1MASK) ? 0x80 : 0;
			s->rgbButtons[4] = (b & SDL_BUTTON_X2MASK) ? 0x80 : 0;
			g_mouseEvents.clear();
		}
		return DI_OK;
	}
	HRESULT GetDeviceData(DWORD objectDataSize, LPDIDEVICEOBJECTDATA data, DWORD* inOut, DWORD flags)
	{
		if (!inOut || objectDataSize != sizeof(DIDEVICEOBJECTDATA)) return DIERR_INVALIDPARAM;
		if (!m_acquired) { *inOut = 0; return DIERR_NOTACQUIRED; }
		PumpEvents();
		std::deque<DIDEVICEOBJECTDATA>& q = m_keyboard ? g_keyEvents : g_mouseEvents;
		DWORD n = 0;
		const DWORD max = *inOut;
		const bool peek = (flags & DIGDD_PEEK) != 0;
		for (std::deque<DIDEVICEOBJECTDATA>::iterator it = q.begin(); it != q.end() && n < max; ++it)
		{
			if (data) data[n] = *it;
			if (!m_keyboard)
			{
				if (it->dwOfs == DIMOFS_X) g_mouseAccum[0] -= (LONG)it->dwData;
				else if (it->dwOfs == DIMOFS_Y) g_mouseAccum[1] -= (LONG)it->dwData;
				else if (it->dwOfs == DIMOFS_Z) g_mouseAccum[2] -= (LONG)it->dwData;
			}
			++n;
		}
		if (!peek) q.erase(q.begin(), q.begin() + n);
		*inOut = n;
		return DI_OK;
	}
	HRESULT GetObjectInfo(LPDIDEVICEOBJECTINSTANCE info, DWORD obj, DWORD how)
	{
		if (!info || how != DIPH_BYOFFSET) return DIERR_INVALIDPARAM;
		const char* name = NULL;
		if (m_keyboard)
		{
			if (obj < 256 && g_dikToSdl[obj])
				name = SDL_GetScancodeName(g_dikToSdl[obj]);
		}
		else
		{
			static const char* const kMouse[] = { "Left Button", "Right Button", "Middle Button", "Button 4", "Button 5",
			                                      "Button 6", "Button 7", "Button 8" };
			if (obj == DIMOFS_X) name = "X-axis";
			else if (obj == DIMOFS_Y) name = "Y-axis";
			else if (obj == DIMOFS_Z) name = "Wheel";
			else if (obj >= DIMOFS_BUTTON0 && obj <= DIMOFS_BUTTON7) name = kMouse[obj - DIMOFS_BUTTON0];
		}
		if (!name || !name[0]) return DIERR_INVALIDPARAM;
		info->dwOfs = obj;
		snprintf(info->tszName, sizeof(info->tszName), "%s", name);
		return DI_OK;
	}
	ULONG Release()
	{
		Unacquire();
		delete this;
		return 0;
	}

private:
	// Exclusive mouse = the game owns the pointer: SDL relative mode (hidden,
	// confined, raw deltas), the equivalent of DirectInput exclusive mode.
	void ApplyMouseMode()
	{
		if (m_keyboard || !SDL_WasInit(SDL_INIT_VIDEO))
			return;
		SDL_SetRelativeMouseMode((m_acquired && m_exclusive) ? SDL_TRUE : SDL_FALSE);
	}

	bool m_keyboard;
	bool m_acquired;
	bool m_exclusive;
	DWORD m_bufferSize;
};

class CDirectInput : public IDirectInput8
{
public:
	HRESULT CreateDevice(REFGUID guid, LPDIRECTINPUTDEVICE8* device, void*)
	{
		if (!device) return DIERR_INVALIDPARAM;
		if (&guid == &GUID_SysKeyboard || !memcmp(&guid, &GUID_SysKeyboard, sizeof(GUID)))
			*device = new CDevice(true);
		else if (&guid == &GUID_SysMouse || !memcmp(&guid, &GUID_SysMouse, sizeof(GUID)))
			*device = new CDevice(false);
		else
		{
			*device = NULL;
			return DIERR_DEVICENOTREG;
		}
		return DI_OK;
	}
	ULONG Release()
	{
		delete this;
		return 0;
	}
};

// Shifted characters of the US layout for non-letter keys. SDL gives the
// unshifted character of the active layout; letters are upper-cased.
char ShiftUS(char c)
{
	switch (c)
	{
	case '1': return '!'; case '2': return '@'; case '3': return '#'; case '4': return '$'; case '5': return '%';
	case '6': return '^'; case '7': return '&'; case '8': return '*'; case '9': return '('; case '0': return ')';
	case '-': return '_'; case '=': return '+'; case '[': return '{'; case ']': return '}'; case '\\': return '|';
	case ';': return ':'; case '\'': return '"'; case ',': return '<'; case '.': return '>'; case '/': return '?';
	case '`': return '~';
	default: return c;
	}
}
}  // namespace

HRESULT DirectInput8Create(HINSTANCE, DWORD, REFIID, void** out, void*)
{
	if (!out) return DIERR_INVALIDPARAM;
	InitScanTables();
	// The renderer creates the window; this only makes sure SDL's event
	// system is up so devices can be read (the subsystem is reference-counted).
	SDL_InitSubSystem(SDL_INIT_EVENTS);
	*out = static_cast<IDirectInput8*>(new CDirectInput);
	return DI_OK;
}

HKL GetKeyboardLayout(DWORD) { return NULL; }
UINT MapVirtualKeyEx(UINT code, UINT, HKL) { return code; }
UINT MapVirtualKey(UINT code, UINT) { return code; }

int ToAsciiEx(UINT, UINT scan, const unsigned char* state, WORD* out, UINT, HKL)
{
	InitScanTables();
	if (!out || scan >= 256 || !g_dikToSdl[scan])
		return 0;
	if (state && (state[VK_CONTROL] & 0x80) && (state[VK_MENU] & 0x80))
		return 0;   // AltGr characters: not supported yet
	// Layout-aware once video is up; before that SDL falls back to US QWERTY.
	SDL_Keycode key = SDL_GetKeyFromScancode(g_dikToSdl[scan]);
	if (key <= 0 || key >= 127 || key < 32)
		return 0;   // not a printable ASCII character (numpad, function keys, non-ASCII layouts)
	char c = (char)key;
	const bool shift = state && (state[VK_SHIFT] & 0x80);
	const bool caps = state && (state[VK_CAPITAL] & 0x01);
	if (isalpha((unsigned char)c))
		c = (shift != caps) ? (char)toupper((unsigned char)c) : (char)tolower((unsigned char)c);
	else if (shift)
		c = ShiftUS(c);
	out[0] = (WORD)(unsigned char)c;
	return 1;
}
int ToAscii(UINT vk, UINT scan, const unsigned char* state, WORD* out, UINT flags)
{
	return ToAsciiEx(vk, scan, state, out, flags, NULL);
}

SHORT GetKeyState(int vk)
{
	if (!SDL_WasInit(SDL_INIT_VIDEO))
		return 0;
	SDL_Keymod mod = SDL_GetModState();
	switch (vk)
	{
	case VK_CAPITAL: return (mod & KMOD_CAPS) ? 1 : 0;
	case VK_NUMLOCK: return (mod & KMOD_NUM) ? 1 : 0;
	case VK_SCROLL:  return 0;   // SDL does not track the scroll lock toggle
	case VK_SHIFT:   return (mod & KMOD_SHIFT) ? (SHORT)0x8000 : 0;
	case VK_CONTROL: return (mod & KMOD_CTRL) ? (SHORT)0x8000 : 0;
	case VK_MENU:    return (mod & KMOD_ALT) ? (SHORT)0x8000 : 0;
	default:         return 0;
	}
}
SHORT GetAsyncKeyState(int vk)
{
	if (!SDL_WasInit(SDL_INIT_VIDEO))
		return 0;
	Uint32 b = SDL_GetMouseState(NULL, NULL);
	switch (vk)
	{
	case VK_LBUTTON: return (b & SDL_BUTTON_LMASK) ? (SHORT)0x8000 : 0;
	case VK_RBUTTON: return (b & SDL_BUTTON_RMASK) ? (SHORT)0x8000 : 0;
	case VK_MBUTTON: return (b & SDL_BUTTON_MMASK) ? (SHORT)0x8000 : 0;
	default:         return GetKeyState(vk);
	}
}
BOOL GetCursorPos(POINT* p)
{
	if (!p) return FALSE;
	int x = 0, y = 0;
	if (SDL_WasInit(SDL_INIT_VIDEO)) SDL_GetGlobalMouseState(&x, &y);
	p->x = x; p->y = y;
	return TRUE;
}
BOOL SetCursorPos(int x, int y)
{
	return SDL_WasInit(SDL_INIT_VIDEO) && SDL_WarpMouseGlobal(x, y) == 0;
}
BOOL GetWindowRect(HWND, RECT* r)
{
	if (!r) return FALSE;
	memset(r, 0, sizeof(*r));
	SDL_Window* w = SDL_WasInit(SDL_INIT_VIDEO) ? SDL_GetMouseFocus() : NULL;
	if (!w) w = SDL_GetKeyboardFocus();
	if (!w) return FALSE;
	int x, y, cx, cy;
	SDL_GetWindowPosition(w, &x, &y);
	SDL_GetWindowSize(w, &cx, &cy);
	r->left = x; r->top = y; r->right = x + cx; r->bottom = y + cy;
	return TRUE;
}
int GetSystemMetrics(int index)
{
	SDL_DisplayMode m;
	if (!SDL_WasInit(SDL_INIT_VIDEO) || SDL_GetDesktopDisplayMode(0, &m) != 0)
		return 0;
	return (index == SM_CXSCREEN || index == SM_CXFULLSCREEN) ? m.w : (index == SM_CYSCREEN || index == SM_CYFULLSCREEN) ? m.h : 0;
}
