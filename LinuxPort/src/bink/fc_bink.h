// Far Cry Linux port: the part of the Bink video API that the game's video
// panel (CryGame/UIVideoPanel.cpp) uses, implemented on FFmpeg in
// bink_ffmpeg.cpp. Our own declarations, not RAD's header.
#pragma once

struct FcBinkPlayer;

struct BINK
{
  unsigned long Width;      // frame size
  unsigned long Height;
  unsigned long Frames;     // number of frames
  unsigned long FrameNum;   // current frame, 1-based
  FcBinkPlayer *player;
};
typedef BINK *HBINK;

// BinkOpen flags
#define BINKSNDTRACK   0x00004000L   // use the track chosen with BinkSetSoundTrack
#define BINKFROMMEMORY 0x04000000L   // (only the built-in logo; not supported)

// BinkCopyToBuffer flags
#define BINKSURFACE32  3             // 32-bit BGRA (D3D A8R8G8B8 / X8R8G8B8 memory order)
#define BINKCOPYALL    0x80000000L

HBINK BinkOpen(const char *name, unsigned int flags);
void BinkClose(HBINK bink);
char *BinkGetError();
int BinkWait(HBINK bink);
int BinkDoFrame(HBINK bink);
void BinkNextFrame(HBINK bink);
int BinkCopyToBuffer(HBINK bink, void *dest, int destPitch, unsigned int destHeight, unsigned int destX,
                     unsigned int destY, unsigned int flags);
int BinkPause(HBINK bink, int pause);
void BinkSetSoundTrack(unsigned int count, unsigned long *tracks);
void BinkSetVolume(HBINK bink, unsigned int track, int volume);   // 0..32768 = 0..1, up to 65536
void BinkSetPan(HBINK bink, unsigned int track, int pan);         // 0 left, 32768 centre, 65536 right
void BinkSetFrameRate(unsigned int rate, unsigned int div);
int BinkSetSoundOnOff(HBINK bink, int on);
int BinkSetVideoOnOff(HBINK bink, int on);
void *BinkLogoAddress();
int BinkSoundUseDirectSound(void *);
int BinkSoundUseWaveOut();
