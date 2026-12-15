// Far Cry Linux port: CJoystick without a joystick.
//
// CryInput/Joystick.cpp reads joysticks through the Win32 multimedia API
// (joyGetPosEx). Until gamepads are supported through SDL's game controller
// API, this version reports that no joystick is connected; the rest of the
// input system does not depend on one.
#include "StdAfx.h"
#include "Joystick.h"
#include <ILog.h>

CJoystick::CJoystick()
	: m_initialized(false), m_hatswitch(false), m_numbuttons(0), m_joytime(0.0f), m_numjoysticks(0),
	  m_vAnalog1Dir(NULL), m_vAnalog2Dir(NULL), m_pLog(NULL)
{
	memset(m_buttons, 0, sizeof(m_buttons));
	memset(m_dirs, 0, sizeof(m_dirs));
	memset(m_hatdirs, 0, sizeof(m_hatdirs));
}

CJoystick::~CJoystick() {}

bool CJoystick::Init(ILog* pLog)
{
	m_pLog = pLog;
	return false;   // "Cannot initialize joystick": CInput carries on without one
}

void CJoystick::Update() {}
void CJoystick::ShutDown() {}
int CJoystick::GetNumButtons() { return 0; }
bool CJoystick::IsButtonPressed(int) { return false; }
int CJoystick::GetDir() { return 0; }
int CJoystick::GetHatDir() { return 0; }
Vec3 CJoystick::GetAnalog1Dir(unsigned int) const { return Vec3(0, 0, 0); }
Vec3 CJoystick::GetAnalog2Dir(unsigned int) const { return Vec3(0, 0, 0); }
