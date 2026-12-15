// Tests for the DirectInput-on-SDL2 shim (LinuxPort/src/input_sdl/dinput_sdl.cpp).
// Runs with SDL's offscreen video driver and pushes synthetic SDL events.
#include "StdAfx.h"
#include <dinput.h>
#include <SDL.h>
#include "check.hpp"

static void PushKey(SDL_Scancode sc, bool down)
{
	SDL_Event e;
	memset(&e, 0, sizeof(e));
	e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
	e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
	e.key.keysym.scancode = sc;
	SDL_PushEvent(&e);
}

int main()
{
	setenv("SDL_VIDEODRIVER", "offscreen", 1);
	CHECK(SDL_Init(SDL_INIT_VIDEO) == 0);

	LPDIRECTINPUT8 di = NULL;
	CHECK(DirectInput8Create(NULL, DIRECTINPUT_VERSION, IID_IDirectInput8, (void**)&di, NULL) == DI_OK);
	CHECK(di != NULL);

	LPDIRECTINPUTDEVICE8 kb = NULL, mouse = NULL;
	CHECK(di->CreateDevice(GUID_SysKeyboard, &kb, NULL) == DI_OK);
	CHECK(di->CreateDevice(GUID_SysMouse, &mouse, NULL) == DI_OK);
	CHECK(kb->SetDataFormat(&c_dfDIKeyboard) == DI_OK);
	CHECK(kb->SetDataFormat(&c_dfDIMouse2) == DIERR_INVALIDPARAM);
	CHECK(mouse->SetDataFormat(&c_dfDIMouse2) == DI_OK);
	DIPROPDWORD dipdw = { { sizeof(DIPROPDWORD), sizeof(DIPROPHEADER), 0, DIPH_DEVICE }, 32 };
	CHECK(kb->SetProperty(DIPROP_BUFFERSIZE, &dipdw.diph) == DI_OK);

	// Not acquired: no data, as in DirectInput.
	DIDEVICEOBJECTDATA data[16];
	DWORD n = 16;
	CHECK(kb->GetDeviceData(sizeof(DIDEVICEOBJECTDATA), data, &n, 0) == DIERR_NOTACQUIRED && n == 0);

	CHECK(kb->Acquire() == DI_OK);
	CHECK(mouse->Acquire() == DI_OK);

	// Keys arrive as DirectInput scan codes, pressed = 0x80, released = 0.
	PushKey(SDL_SCANCODE_W, true);
	PushKey(SDL_SCANCODE_LSHIFT, true);
	PushKey(SDL_SCANCODE_W, false);
	PushKey(SDL_SCANCODE_KP_ENTER, true);
	n = 16;
	CHECK(kb->GetDeviceData(sizeof(DIDEVICEOBJECTDATA), data, &n, 0) == DI_OK);
	CHECK(n == 4);
	if (n == 4)
	{
		CHECK(data[0].dwOfs == DIK_W && data[0].dwData == 0x80);
		CHECK(data[1].dwOfs == DIK_LSHIFT && data[1].dwData == 0x80);
		CHECK(data[2].dwOfs == DIK_W && data[2].dwData == 0);
		CHECK(data[3].dwOfs == DIK_NUMPADENTER);
		CHECK(data[0].dwSequence < data[1].dwSequence);
	}
	n = 16;
	CHECK(kb->GetDeviceData(sizeof(DIDEVICEOBJECTDATA), data, &n, 0) == DI_OK && n == 0);   // consumed

	// Peek leaves events queued; a small buffer returns them in parts.
	PushKey(SDL_SCANCODE_A, true);
	PushKey(SDL_SCANCODE_B, true);
	PushKey(SDL_SCANCODE_C, true);
	n = 16;
	CHECK(kb->GetDeviceData(sizeof(DIDEVICEOBJECTDATA), data, &n, DIGDD_PEEK) == DI_OK && n == 3);
	n = 2;
	CHECK(kb->GetDeviceData(sizeof(DIDEVICEOBJECTDATA), data, &n, 0) == DI_OK && n == 2);
	CHECK(data[0].dwOfs == DIK_A && data[1].dwOfs == DIK_B);
	n = 16;
	CHECK(kb->GetDeviceData(sizeof(DIDEVICEOBJECTDATA), data, &n, 0) == DI_OK && n == 1 && data[0].dwOfs == DIK_C);

	// Key repeats are not reported (DirectInput reports changes only).
	SDL_Event rep;
	memset(&rep, 0, sizeof(rep));
	rep.type = SDL_KEYDOWN; rep.key.repeat = 1; rep.key.keysym.scancode = SDL_SCANCODE_D;
	SDL_PushEvent(&rep);
	n = 16;
	CHECK(kb->GetDeviceData(sizeof(DIDEVICEOBJECTDATA), data, &n, 0) == DI_OK && n == 0);

	// Mouse: relative motion, wheel in units of 120, buttons as offsets.
	SDL_Event m;
	memset(&m, 0, sizeof(m));
	m.type = SDL_MOUSEMOTION; m.motion.xrel = 5; m.motion.yrel = -3;
	SDL_PushEvent(&m);
	memset(&m, 0, sizeof(m));
	m.type = SDL_MOUSEWHEEL; m.wheel.y = 2; m.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
	SDL_PushEvent(&m);
	memset(&m, 0, sizeof(m));
	m.type = SDL_MOUSEBUTTONDOWN; m.button.button = SDL_BUTTON_RIGHT;
	SDL_PushEvent(&m);
	n = 16;
	CHECK(mouse->GetDeviceData(sizeof(DIDEVICEOBJECTDATA), data, &n, 0) == DI_OK);
	CHECK(n == 4);
	if (n == 4)
	{
		CHECK(data[0].dwOfs == DIMOFS_X && (int)data[0].dwData == 5);
		CHECK(data[1].dwOfs == DIMOFS_Y && (int)data[1].dwData == -3);
		CHECK(data[2].dwOfs == DIMOFS_Z && (int)data[2].dwData == 240);
		CHECK(data[3].dwOfs == DIMOFS_BUTTON1 && data[3].dwData == 0x80);
	}
	// Unbuffered state: deltas accumulate between reads, without double counting.
	memset(&m, 0, sizeof(m));
	m.type = SDL_MOUSEMOTION; m.motion.xrel = 7; m.motion.yrel = 1;
	SDL_PushEvent(&m);
	DIMOUSESTATE2 st;
	CHECK(mouse->GetDeviceState(sizeof(st), &st) == DI_OK);
	CHECK(st.lX == 7 && st.lY == 1 && st.lZ == 0);
	CHECK(mouse->GetDeviceState(sizeof(st), &st) == DI_OK && st.lX == 0);

	// Key names come from SDL.
	DIDEVICEOBJECTINSTANCE info;
	memset(&info, 0, sizeof(info));
	CHECK(kb->GetObjectInfo(&info, DIK_SPACE, DIPH_BYOFFSET) == DI_OK && strcmp(info.tszName, "Space") == 0);
	CHECK(mouse->GetObjectInfo(&info, DIMOFS_BUTTON0, DIPH_BYOFFSET) == DI_OK && strcmp(info.tszName, "Left Button") == 0);
	CHECK(kb->GetObjectInfo(&info, 0x00, DIPH_BYOFFSET) == DIERR_INVALIDPARAM);

	// Characters from scan codes, with shift and caps lock.
	unsigned char state[256];
	WORD ch[2];
	memset(state, 0, sizeof(state));
	CHECK(ToAsciiEx(0, DIK_A, state, ch, 0, NULL) == 1 && ch[0] == 'a');
	CHECK(ToAsciiEx(0, DIK_1, state, ch, 0, NULL) == 1 && ch[0] == '1');
	CHECK(ToAsciiEx(0, DIK_F1, state, ch, 0, NULL) == 0);
	state[VK_SHIFT] = 0x80;
	CHECK(ToAsciiEx(0, DIK_A, state, ch, 0, NULL) == 1 && ch[0] == 'A');
	CHECK(ToAsciiEx(0, DIK_1, state, ch, 0, NULL) == 1 && ch[0] == '!');
	CHECK(ToAsciiEx(0, DIK_SLASH, state, ch, 0, NULL) == 1 && ch[0] == '?');
	state[VK_CAPITAL] = 0x01;   // shift + caps lock: lower case again
	CHECK(ToAsciiEx(0, DIK_A, state, ch, 0, NULL) == 1 && ch[0] == 'a');
	state[VK_SHIFT] = 0;
	CHECK(ToAsciiEx(0, DIK_A, state, ch, 0, NULL) == 1 && ch[0] == 'A');
	CHECK(ToAsciiEx(0, DIK_SPACE, state, ch, 0, NULL) == 1 && ch[0] == ' ');

	CHECK(kb->Unacquire() == DI_OK);
	kb->Release();
	mouse->Release();
	di->Release();
	SDL_Quit();
	return check_report("dinput_tests");
}
