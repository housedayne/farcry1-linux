////////////////////////////////////////////////////////////////////////////
//  Far Cry Linux port: silent stand-in sound module (crysoundsystem.so).
//
//  The real CrySoundSystem links Crytek's closed FMOD 3 library and cannot be
//  built; Crytek's own Linux code (for the dedicated server) simply ran
//  without a sound system. The game client, however, calls the sound and
//  music systems in some 60 places without checking for NULL (for example
//  when the in-game menu closes), so it needs one.
//
//  This module implements ISoundSystem, ISound and IMusicSystem with no-ops.
//  LoadSound returns a real (silent) sound object, because callers keep and
//  use what it returns. An OpenAL module will later take its place under the
//  same name.
////////////////////////////////////////////////////////////////////////////
#include <platform.h>
#include <ISystem.h>
#include <ILog.h>
#include <ISound.h>
#include <string>

namespace
{

class CNullSound : public ISound
{
public:
	CNullSound(const char *name, int id) : m_name(name ? name : ""), m_id(id), m_ref(0) {}

	void AddEventListener(ISoundEventListener *) {}
	void RemoveEventListener(ISoundEventListener *) {}
	bool IsPlaying() { return false; }
	bool IsPlayingVirtual() { return false; }
	bool IsLoading() { return false; }
	bool IsLoaded() { return true; }
	void Play(float, bool, bool) {}
	void PlayFadeUnderwater(float, bool, bool) {}
	void Stop() {}
	const char *GetName() { return m_name.c_str(); }
	const int GetId() { return m_id; }
	void SetLoopMode(bool) {}
	bool Preload() { return true; }
	unsigned int GetCurrentSamplePos(bool) { return 0; }
	void SetCurrentSamplePos(unsigned int, bool) {}
	void SetPitching(float) {}
	void SetRatio(float) {}
	int GetFrequency() { return 44100; }
	void SetPitch(int) {}
	void SetPan(int) {}
	void SetMinMaxDistance(float, float) {}
	void SetConeAngles(float, float) {}
	void AddToScaleGroup(int) {}
	void RemoveFromScaleGroup(int) {}
	void SetScaleGroup(unsigned int) {}
	void SetVolume(int v) { m_volume = v; }
	int GetVolume() { return m_volume; }
	void SetPosition(const Vec3 &p) { m_pos = p; }
	const bool GetPosition(Vec3 &p) { p = m_pos; return true; }
	void SetVelocity(const Vec3 &) {}
	Vec3 GetVelocity() { return Vec3(0, 0, 0); }
	void SetDirection(const Vec3 &) {}
	Vec3 GetDirection() { return Vec3(0, 0, 0); }
	void SetLoopPoints(const int, const int) {}
	bool IsRelative() const { return false; }
	int AddRef() { return ++m_ref; }
	int Release()
	{
		int r = --m_ref;
		if (r <= 0)
			delete this;
		return r;
	}
	void SetSoundProperties(float) {}
	void FXEnable(int) {}
	void FXSetParamEQ(float, float, float) {}
	int GetLengthMs() { return 0; }
	int GetLength() { return 0; }
	void SetSoundPriority(unsigned char) {}

private:
	std::string m_name;
	int m_id;
	int m_ref;
	int m_volume = 255;
	Vec3 m_pos = Vec3(0, 0, 0);
};

class CEmptyStringIt : public IStringItVec
{
public:
	bool IsEnd() { return true; }
	const char *Next() { return ""; }
	void MoveFirst() {}
	void AddRef() { ++m_ref; }
	void Release() { if (--m_ref <= 0) delete this; }
private:
	int m_ref = 0;
};

class CNullMusicSystem : public IMusicSystem
{
public:
	explicit CNullMusicSystem(ISystem *sys) : m_sys(sys) { m_status.bPlaying = false; }
	void Release() { delete this; }
	ISystem *GetSystem() { return m_sys; }
	int GetBytesPerSample() { return 4; }
	IMusicSystemSink *SetSink(IMusicSystemSink *s) { IMusicSystemSink *o = m_sink; m_sink = s; return o; }
	bool SetData(SMusicData *data, bool bNoRelease)
	{
		// The caller hands over ownership unless bNoRelease; give it back at once.
		if (data && m_sink && !bNoRelease)
			m_sink->ReleaseData(data);
		return true;
	}
	void Unload() {}
	void Pause(bool) {}
	void EnableEventProcessing(bool) {}
	bool ResetThemeOverride() { return true; }
	bool SetTheme(const char *t, bool) { m_theme = t ? t : ""; return true; }
	const char *GetTheme() { return m_theme.c_str(); }
	bool SetMood(const char *m) { m_mood = m ? m : ""; return true; }
	bool SetDefaultMood(const char *) { return true; }
	const char *GetMood() { return m_mood.c_str(); }
	IStringItVec *GetThemes() { return new CEmptyStringIt; }
	IStringItVec *GetMoods(const char *) { return new CEmptyStringIt; }
	bool AddMusicMoodEvent(const char *, float) { return true; }
	void Update() {}
	SMusicSystemStatus *GetStatus() { return &m_status; }
	void GetMemoryUsage(ICrySizer *) {}
	bool LoadMusicDataFromLUA(IScriptSystem *, const char *) { return true; }
	bool StreamOGG() { return false; }
	void LogMsg(const char *, ...) {}
	bool LoadFromXML(const char *, bool) { return true; }
	void UpdateTheme(SMusicTheme *) {}
	void UpdateMood(SMusicMood *) {}
	void UpdatePattern(SPatternDef *) {}
	void RenamePattern(const char *, const char *) {}
	void PlayPattern(const char *, bool) {}
	void DeletePattern(const char *) {}
	void Silence() {}

private:
	ISystem *m_sys;
	IMusicSystemSink *m_sink = NULL;
	std::string m_theme, m_mood;
	SMusicSystemStatus m_status;
};

class CNullSoundSystem : public ISoundSystem
{
public:
	explicit CNullSoundSystem(ISystem *sys) : m_sys(sys) {}
	void Release() { delete this; }
	void Update() {}
	IMusicSystem *CreateMusicSystem() { return new CNullMusicSystem(m_sys); }
	ISound *LoadSound(const char *file, int) { return new CNullSound(file, ++m_nextId); }
	void SetMasterVolume(unsigned char) {}
	void SetMasterVolumeScale(float, bool) {}
	ISound *GetSound(int) { return NULL; }
	void PlaySound(int) {}
	void SetListener(const CCamera &, const Vec3 &) {}
	void RecomputeSoundOcclusion(bool, bool, bool) {}
	bool IsEAX(int) { return false; }
	bool SetEaxListenerEnvironment(int, CS_REVERB_PROPERTIES *, int) { return false; }
	bool GetCurrentEaxEnvironment(int &preset, CS_REVERB_PROPERTIES &) { preset = EAX_PRESET_OFF; return false; }
	bool SetGroupScale(int, float) { return true; }
	void Silence() {}
	void Pause(bool, bool) {}
	void Mute(bool) {}
	void GetSoundMemoryUsageInfo(size_t &cur, size_t &max) { cur = 0; max = 0; }
	int GetUsedVoices() { return 0; }
	float GetCPUUsage() { return 0; }
	float GetMusicVolume() { return 0; }
	void CalcDirectionalAttenuation(Vec3 &, Vec3 &, float) {}
	float GetDirectionalAttenuationMaxScale() { return 1.0f; }
	bool UsingDirectionalAttenuation() { return false; }
	void GetMemoryUsage(ICrySizer *) {}
	IVisArea *GetListenerArea() { return NULL; }
	Vec3 GetListenerPos() { return Vec3(0, 0, 0); }
	bool DebuggingSound() { return false; }
	int SetMinSoundPriority(int) { return 0; }
	void LockResources() {}
	void UnlockResources() {}

private:
	ISystem *m_sys;
	int m_nextId = 0;
};

} // namespace

extern "C" __attribute__((visibility("default")))
ISoundSystem *CreateSoundSystem(ISystem *sys, void *)
{
	if (sys && sys->GetILog())
		sys->GetILog()->Log("Using the silent sound system: sound is not ported to Linux yet");
	return new CNullSoundSystem(sys);
}
