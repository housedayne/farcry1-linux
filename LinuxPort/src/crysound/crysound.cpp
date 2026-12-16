////////////////////////////////////////////////////////////////////////////
//  Far Cry Linux port: the "crysound" sound library (FMOD 3.7 API, as
//  declared in CryCommon/crysound64.h) implemented as a software mixer on
//  SDL2 audio.
//
//  Crytek's CrySoundSystem linked a closed build of FMOD 3 named crysound.
//  This is our own implementation of the part of that API the game uses:
//  samples and file streams (WAV: PCM, Microsoft ADPCM, IMA ADPCM; Ogg
//  Vorbis) read through the game's file callbacks (CryPak), user streams
//  fed by a callback (the music system), software channels with volume,
//  pan, frequency, looping and pausing, FMOD 3's 3D model (distance
//  attenuation with min/max distance and rolloff, panning relative to the
//  listener), master volume, and CS_DSP_MixBuffers. Hardware features
//  (DX8 effects, hardware channels) are accepted and ignored; EAX reverb
//  presets drive a software reverb, and velocities give a Doppler shift.
////////////////////////////////////////////////////////////////////////////
#include <crysound64.h>
#include <SDL.h>
#include <vorbis/vorbisfile.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#define EXPORT extern "C" __attribute__((visibility("default")))

namespace
{

// ---------------------------------------------------------------------------
// Data

struct PcmData
{
  std::vector<int16_t> pcm;   // interleaved
  int channels = 1;
  int freq = 44100;
  unsigned frames() const { return channels ? (unsigned)(pcm.size() / channels) : 0; }
};

}

struct CS_SAMPLE
{
  PcmData data;
  unsigned mode = 0;
  unsigned loopStart = 0, loopEnd = 0;   // frames, loopEnd inclusive
  int defFreq = 44100, defVol = 255, defPan = 128, defPri = 128;
  float minDist = 1.0f, maxDist = 1000000000.0f;
};

struct CS_STREAM
{
  // File stream: decoded at open into 'sample'. User stream: callback.
  CS_SAMPLE sample;
  bool user = false;
  CS_STREAMCALLBACK callback = NULL;
  void *userdata = NULL;
  int blockBytes = 0;
  int userChannels = 2;
  bool user8bit = false;
  // User stream ring buffer (int16 interleaved), filled by the feeder thread.
  std::mutex ringLock;
  std::vector<int16_t> ring;
  size_t ringRead = 0, ringFill = 0;
  std::atomic<bool> playing{false};
  std::atomic<bool> closing{false};
  std::atomic<bool> inCallback{false};
  int channel = -1;   // handle of the channel playing it
};

struct CS_DSPUNIT
{
  CS_DSPCALLBACK callback;
  int priority;
  void *userdata;
  bool active;
};

namespace
{

// ---------------------------------------------------------------------------
// Globals

const int kMaxChannels = 256;

struct Channel
{
  bool used = false;
  unsigned gen = 1; // never 0 (see Handle)
  CS_SAMPLE *sample = NULL;
  CS_STREAM *stream = NULL;
  double pos = 0;            // frames
  int freq = 44100;
  int vol = 255, pan = 128;  // pan: 0 left, 128 centre, 255 right, -1 stereo pan
  bool mute = false, paused = false;
  unsigned loopMode = CS_LOOP_OFF;
  bool is3D = false;
  float p[3] = {0, 0, 0};
  float vel[3] = {0, 0, 0};
  int priority = 128;
};

std::recursive_mutex g_lock;   // channels, samples, listener
Channel g_ch[kMaxChannels];
SDL_AudioDeviceID g_dev = 0;
int g_rate = 44100;
bool g_init = false;
int g_sfxMaster = 255;
float g_listener[3] = {0, 0, 0}, g_fwd[3] = {0, 0, 1}, g_up[3] = {0, 1, 0};
float g_listenerVel[3] = {0, 0, 0};
float g_rolloff = 1.0f;
bool g_mono = false;
float g_panSep = 1.0f;
std::atomic<float> g_cpu{0};

CS_OPENCALLBACK g_open = NULL;
CS_CLOSECALLBACK g_close = NULL;
CS_READCALLBACK g_read = NULL;
CS_SEEKCALLBACK g_seek = NULL;
CS_TELLCALLBACK g_tell = NULL;

// Feeder thread for user streams. The game does not call CS_Close at exit,
// so the thread is stopped by StopAtExit (a joinable std::thread destroyed at
// exit would end the process with std::terminate).
std::thread g_feeder;
std::atomic<bool> g_feederRun{false};
void StopFeeder()
{
  g_feederRun = false;
  if (g_feeder.joinable()) g_feeder.join();
}
std::mutex g_streamsLock;
std::vector<CS_STREAM *> g_streams;

struct StopAtExit
{
  ~StopAtExit()
  {
    if (g_dev) SDL_PauseAudioDevice(g_dev, 1);
    StopFeeder();
  }
} g_stopAtExit;

CS_DSPUNIT g_clearUnit = {NULL, CS_DSP_DEFAULTPRIORITY_CLEARUNIT, NULL, true};
CS_DSPUNIT g_sfxUnit = {NULL, CS_DSP_DEFAULTPRIORITY_SFXUNIT, NULL, true};
CS_DSPUNIT g_musicUnit = {NULL, CS_DSP_DEFAULTPRIORITY_MUSICUNIT, NULL, true};
CS_DSPUNIT g_clipUnit = {NULL, CS_DSP_DEFAULTPRIORITY_CLIPANDCOPYUNIT, NULL, true};

// Channel handles: index | generation << 12 (as FMOD 3 does), so a handle
// of a channel that was reused no longer matches. The generation is never 0,
// so no handle is 0: CSound treats a channel <= 0 as "none" and would never
// stop it (the menu music, the first sound played, kept playing in game).
int Handle(int i) { return i | (int)((g_ch[i].gen & 0x7ffff) << 12); }

Channel *Get(int handle)
{
  if (handle < 0)
    return NULL;
  int i = handle & 0xfff;
  if (i >= kMaxChannels || !g_ch[i].used)
    return NULL;
  if ((int)(g_ch[i].gen & 0x7ffff) != (handle >> 12))
    return NULL;
  return &g_ch[i];
}

template <class F> bool ForChannels(int handle, F f)
{
  std::lock_guard<std::recursive_mutex> l(g_lock);
  if (handle == CS_ALL)
  {
    for (auto &c : g_ch)
      if (c.used) f(c);
    return true;
  }
  Channel *c = Get(handle);
  if (!c) return false;
  f(*c);
  return true;
}

void Free(Channel &c)
{
  if (c.stream && c.stream->channel == Handle((int)(&c - g_ch)))
  {
    c.stream->playing = false;
    c.stream->channel = -1;
  }
  c.used = false;
  c.sample = NULL;
  c.stream = NULL;
  c.gen++;
  if ((c.gen & 0x7ffff) == 0) c.gen++;
}

int Alloc(int requested, int priority)
{
  if (requested >= 0 && requested < kMaxChannels)
  {
    if (g_ch[requested].used) Free(g_ch[requested]);
    return requested;
  }
  for (int i = 0; i < kMaxChannels; i++)
    if (!g_ch[i].used) return i;
  // All busy: take the lowest-priority channel (FMOD's rule).
  int best = -1;
  for (int i = 0; i < kMaxChannels; i++)
    if (g_ch[i].priority <= priority && (best < 0 || g_ch[i].priority < g_ch[best].priority))
      best = i;
  if (best >= 0) Free(g_ch[best]);
  return best;
}

// ---------------------------------------------------------------------------
// Decoding

struct Reader
{
  const unsigned char *p;
  size_t n, off = 0;
  Reader(const void *d, size_t len) : p((const unsigned char *)d), n(len) {}
  bool Has(size_t k) const { return off + k <= n; }
  uint32_t U32() { uint32_t v = p[off] | p[off + 1] << 8 | p[off + 2] << 16 | (uint32_t)p[off + 3] << 24; off += 4; return v; }
  uint16_t U16() { uint16_t v = (uint16_t)(p[off] | p[off + 1] << 8); off += 2; return v; }
};

int16_t Clamp16(int v) { return (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }

bool DecodeMsAdpcm(const unsigned char *d, size_t len, int ch, int block, int samplesPerBlock, PcmData &out)
{
  static const int adapt[16] = {230, 230, 230, 230, 307, 409, 512, 614, 768, 614, 512, 409, 307, 230, 230, 230};
  static const int c1[7] = {256, 512, 0, 192, 240, 460, 392}, c2[7] = {0, -256, 0, 64, 0, -208, -232};
  if (ch < 1 || ch > 2 || block <= 0) return false;
  for (size_t b = 0; b + 7 * ch <= len; b += block)
  {
    const unsigned char *p = d + b;
    size_t blen = std::min((size_t)block, len - b);
    int pred[2], delta[2], s1[2], s2[2];
    for (int c = 0; c < ch; c++) pred[c] = std::min((int)*p++, 6);
    for (int c = 0; c < ch; c++) { delta[c] = (int16_t)(p[0] | p[1] << 8); p += 2; }
    for (int c = 0; c < ch; c++) { s1[c] = (int16_t)(p[0] | p[1] << 8); p += 2; }
    for (int c = 0; c < ch; c++) { s2[c] = (int16_t)(p[0] | p[1] << 8); p += 2; }
    for (int c = 0; c < ch; c++) out.pcm.push_back((int16_t)s2[c]);
    for (int c = 0; c < ch; c++) out.pcm.push_back((int16_t)s1[c]);
    int produced = 2;
    const unsigned char *end = d + b + blen;
    int c = 0;
    auto nib = [&](int n) {
      int sn = n & 8 ? n - 16 : n;
      int predv = (s1[c] * c1[pred[c]] + s2[c] * c2[pred[c]]) / 256 + sn * delta[c];
      int16_t v = Clamp16(predv);
      s2[c] = s1[c]; s1[c] = v;
      delta[c] = std::max(16, adapt[n] * delta[c] / 256);
      out.pcm.push_back(v);
      c = (c + 1) % ch;
    };
    while (p < end && produced < samplesPerBlock)
    {
      nib(*p >> 4);
      nib(*p & 15);
      p++;
      if (c == 0) produced += (ch == 1) ? 2 : 1;
    }
  }
  out.channels = ch;
  return true;
}

bool DecodeImaAdpcm(const unsigned char *d, size_t len, int ch, int block, PcmData &out)
{
  static const int steps[89] = {7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
  static const int idxAdj[16] = {-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};
  if (ch < 1 || ch > 2 || block <= 0) return false;
  for (size_t b = 0; b + 4 * ch <= len; b += block)
  {
    const unsigned char *p = d + b, *end = d + std::min(b + block, len);
    int pred[2], idx[2];
    for (int c = 0; c < ch; c++)
    {
      pred[c] = (int16_t)(p[0] | p[1] << 8);
      idx[c] = std::min(88, std::max(0, (int)p[2]));
      p += 4;
    }
    for (int c = 0; c < ch; c++) out.pcm.push_back((int16_t)pred[c]);
    auto step = [&](int c, int n) -> int16_t {
      int s = steps[idx[c]], diff = s >> 3;
      if (n & 4) diff += s;
      if (n & 2) diff += s >> 1;
      if (n & 1) diff += s >> 2;
      pred[c] = n & 8 ? pred[c] - diff : pred[c] + diff;
      pred[c] = Clamp16(pred[c]);
      idx[c] = std::min(88, std::max(0, idx[c] + idxAdj[n]));
      return (int16_t)pred[c];
    };
    // Data comes in groups of 4 bytes (8 samples) per channel.
    while (p + 4 * ch <= end)
    {
      int16_t tmp[2][8];
      for (int c = 0; c < ch; c++)
      {
        for (int k = 0; k < 4; k++)
        {
          tmp[c][k * 2] = step(c, p[k] & 15);
          tmp[c][k * 2 + 1] = step(c, p[k] >> 4);
        }
        p += 4;
      }
      for (int k = 0; k < 8; k++)
        for (int c = 0; c < ch; c++) out.pcm.push_back(tmp[c][k]);
    }
  }
  out.channels = ch;
  return true;
}

bool DecodeWav(const unsigned char *d, size_t len, PcmData &out, unsigned &loopStart, unsigned &loopEnd, bool &hasLoop)
{
  Reader r(d, len);
  if (!r.Has(12) || memcmp(d, "RIFF", 4) || memcmp(d + 8, "WAVE", 4)) return false;
  r.off = 12;
  int fmt = 0, ch = 0, rate = 0, block = 0, bits = 0, spb = 0;
  const unsigned char *data = NULL;
  size_t dataLen = 0;
  hasLoop = false;
  while (r.Has(8))
  {
    char id[4];
    memcpy(id, d + r.off, 4);
    r.off += 4;
    uint32_t size = r.U32();
    size_t start = r.off;
    if (!memcmp(id, "fmt ", 4) && r.Has(16))
    {
      fmt = r.U16(); ch = r.U16(); rate = (int)r.U32(); r.U32(); block = r.U16(); bits = r.U16();
      if (size >= 20 && r.Has(4)) { r.U16(); spb = r.U16(); }
    }
    else if (!memcmp(id, "data", 4))
    {
      data = d + start;
      dataLen = std::min((size_t)size, len - start);
    }
    else if (!memcmp(id, "smpl", 4) && size >= 36 + 24 && r.Has(60))
    {
      r.off = start + 28;
      if (r.U32() > 0)   // number of loops
      {
        r.off = start + 36 + 8;
        loopStart = r.U32();
        loopEnd = r.U32();
        hasLoop = true;
      }
    }
    r.off = start + size + (size & 1);
  }
  if (!data || ch < 1 || ch > 2 || rate <= 0) return false;
  out.freq = rate;
  out.channels = ch;
  out.pcm.clear();
  switch (fmt)
  {
    case 1:   // PCM
    case 0xfffe:
      if (bits == 8)
        for (size_t i = 0; i < dataLen; i++) out.pcm.push_back((int16_t)((data[i] - 128) << 8));
      else if (bits == 16)
        for (size_t i = 0; i + 1 < dataLen; i += 2) out.pcm.push_back((int16_t)(data[i] | data[i + 1] << 8));
      else if (bits == 24)
        for (size_t i = 0; i + 2 < dataLen; i += 3) out.pcm.push_back((int16_t)(data[i + 1] | data[i + 2] << 8));
      else
        return false;
      return true;
    case 2:
      return DecodeMsAdpcm(data, dataLen, ch, block, spb ? spb : (block - 7 * ch) * 2 / ch + 2, out);
    case 0x11:
      return DecodeImaAdpcm(data, dataLen, ch, block, out);
  }
  return false;
}

struct OggMem { const unsigned char *d; size_t n, off; };
size_t OggRead(void *ptr, size_t size, size_t nmemb, void *src)
{
  OggMem *m = (OggMem *)src;
  size_t want = size * nmemb, have = m->n - m->off;
  if (want > have) want = have;
  memcpy(ptr, m->d + m->off, want);
  m->off += want;
  return size ? want / size : 0;
}
int OggSeek(void *src, ogg_int64_t off, int whence)
{
  OggMem *m = (OggMem *)src;
  ogg_int64_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? (ogg_int64_t)m->off : (ogg_int64_t)m->n;
  ogg_int64_t p = base + off;
  if (p < 0 || p > (ogg_int64_t)m->n) return -1;
  m->off = (size_t)p;
  return 0;
}
long OggTell(void *src) { return (long)((OggMem *)src)->off; }

bool DecodeOgg(const unsigned char *d, size_t len, PcmData &out)
{
  OggMem m = {d, len, 0};
  ov_callbacks cb = {OggRead, OggSeek, NULL, OggTell};
  OggVorbis_File vf;
  if (ov_open_callbacks(&m, &vf, NULL, 0, cb) != 0) return false;
  vorbis_info *vi = ov_info(&vf, -1);
  if (!vi || vi->channels < 1 || vi->channels > 2) { ov_clear(&vf); return false; }
  out.channels = vi->channels;
  out.freq = (int)vi->rate;
  out.pcm.clear();
  char buf[8192];
  int section;
  for (;;)
  {
    long n = ov_read(&vf, buf, sizeof(buf), 0, 2, 1, &section);
    if (n <= 0) break;
    size_t old = out.pcm.size();
    out.pcm.resize(old + n / 2);
    memcpy(&out.pcm[old], buf, (size_t)n & ~(size_t)1);
  }
  ov_clear(&vf);
  return !out.pcm.empty();
}

// Raw PCM described by the mode flags (CS_LOADRAW).
bool DecodeRaw(const unsigned char *d, size_t len, unsigned mode, PcmData &out)
{
  out.channels = (mode & CS_STEREO) ? 2 : 1;
  out.freq = 44100;
  out.pcm.clear();
  if (mode & CS_8BITS)
  {
    bool uns = (mode & CS_UNSIGNED) != 0;
    for (size_t i = 0; i < len; i++) out.pcm.push_back((int16_t)(((int)d[i] - (uns ? 128 : 0)) << 8));
  }
  else
    for (size_t i = 0; i + 1 < len; i += 2) out.pcm.push_back((int16_t)(d[i] | d[i + 1] << 8));
  return true;
}

bool Decode(const unsigned char *d, size_t len, unsigned mode, CS_SAMPLE &s)
{
  bool hasLoop = false;
  unsigned ls = 0, le = 0;
  bool ok;
  if (mode & CS_LOADRAW) ok = DecodeRaw(d, len, mode, s.data);
  else if (len >= 4 && !memcmp(d, "RIFF", 4)) ok = DecodeWav(d, len, s.data, ls, le, hasLoop);
  else if (len >= 4 && !memcmp(d, "OggS", 4)) ok = DecodeOgg(d, len, s.data);
  else ok = false;
  if (!ok) return false;
  if ((mode & CS_FORCEMONO) && s.data.channels == 2)
  {
    std::vector<int16_t> m(s.data.frames());
    for (size_t i = 0; i < m.size(); i++) m[i] = (int16_t)((s.data.pcm[2 * i] + s.data.pcm[2 * i + 1]) / 2);
    s.data.pcm.swap(m);
    s.data.channels = 1;
  }
  s.defFreq = s.data.freq;
  unsigned frames = s.data.frames();
  s.loopStart = hasLoop ? std::min(ls, frames ? frames - 1 : 0) : 0;
  s.loopEnd = hasLoop ? std::min(le, frames ? frames - 1 : 0) : (frames ? frames - 1 : 0);
  s.mode = mode;
  return true;
}

// Reads a whole file through the game's file callbacks (CryPak), or libc.
bool ReadFile(const char *name, std::vector<unsigned char> &out)
{
  out.clear();
  if (g_open && g_read && g_close)
  {
    void *h = g_open(name);
    if (!h) return false;
    char buf[65536];
    int n;
    while ((n = g_read(buf, sizeof(buf), h)) > 0) out.insert(out.end(), buf, buf + n);
    g_close(h);
    return !out.empty();
  }
  FILE *f = fopen(name, "rb");
  if (!f) return false;
  char buf[65536];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out.insert(out.end(), buf, buf + n);
  fclose(f);
  return !out.empty();
}

// ---------------------------------------------------------------------------
// Reverb: the EAX environment the game sets per area (CS_Reverb_SetProperties)
// drives a Freeverb-style reverb (comb and all-pass filters) with early
// reflections. Only 3D sounds are sent to it, as EAX applied to 3D voices;
// music and interface sounds stay dry. Levels are in millibels as in EAX.

struct Comb
{
  std::vector<float> buf;
  size_t i = 0;
  float store = 0;
  float Process(float in, float feedback, float damp)
  {
    float out = buf[i];
    store = out * (1 - damp) + store * damp;
    buf[i] = in + store * feedback;
    if (++i >= buf.size()) i = 0;
    return out;
  }
};

struct Allpass
{
  std::vector<float> buf;
  size_t i = 0;
  float Process(float in)
  {
    float b = buf[i];
    float out = b - in;
    buf[i] = in + b * 0.5f;
    if (++i >= buf.size()) i = 0;
    return out;
  }
};

struct Reverb
{
  static const int kCombs = 8, kAllpasses = 4;
  Comb comb[2][kCombs];
  Allpass ap[2][kAllpasses];
  std::vector<float> pre;          // pre-delay line (mono send)
  size_t preI = 0;
  float lpState = 0;               // RoomHF low-pass
  int rate = 0;
  float size = -1;
  // Target and current (smoothed) parameters.
  float tRoom = 0, room = 0, tRefl = 0, refl = 0, tLate = 0, late = 0;
  float hfGain = 1, decay = 1.49f, hfRatio = 0.83f;
  float reflDelay = 0.007f, lateDelay = 0.011f;

  void Build(int r, float envSize)
  {
    static const int kCombLen[kCombs] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
    static const int kApLen[kAllpasses] = {556, 441, 341, 225};
    float scale = (float)r / 44100.0f * std::max(0.4f, std::min(2.0f, envSize / 7.5f));
    for (int s = 0; s < 2; s++)
    {
      for (int k = 0; k < kCombs; k++) { comb[s][k].buf.assign((size_t)std::max(16.0f, (kCombLen[k] + s * 23) * scale), 0.0f); comb[s][k].i = 0; comb[s][k].store = 0; }
      for (int k = 0; k < kAllpasses; k++) { ap[s][k].buf.assign((size_t)std::max(8.0f, (kApLen[k] + s * 23) * (float)r / 44100.0f), 0.0f); ap[s][k].i = 0; }
    }
    pre.assign((size_t)(0.5 * r) + 1, 0.0f);
    preI = 0;
    rate = r;
    size = envSize;
  }

  static float MilliBel(int mb) { return mb <= -10000 ? 0.0f : powf(10.0f, mb / 2000.0f); }

  void Set(const CS_REVERB_PROPERTIES &p)
  {
    tRoom = MilliBel(p.Room);
    hfGain = MilliBel(p.RoomHF);
    tRefl = MilliBel(std::min(p.Reflections, 1000));
    tLate = MilliBel(std::min(p.Reverb, 2000));
    decay = std::max(0.1f, std::min(20.0f, p.DecayTime));
    hfRatio = std::max(0.1f, std::min(2.0f, p.DecayHFRatio));
    reflDelay = std::max(0.0f, std::min(0.3f, p.ReflectionsDelay));
    lateDelay = std::max(0.0f, std::min(0.1f, p.ReverbDelay));
    if (fabsf(p.EnvSize - size) > 0.5f && rate) Build(rate, p.EnvSize);
  }

  // in: mono send, frames; out: interleaved stereo, added to.
  void Process(const float *in, float *out, int frames)
  {
    if (!rate) return;
    bool silent = tRoom == 0 && room < 1e-4f;
    if (silent) return;
    // Feedback per comb for the decay time (-60 dB after 'decay' seconds),
    // damping from the high-frequency decay ratio.
    float fb[kCombs];
    for (int k = 0; k < kCombs; k++)
      fb[k] = std::min(0.98f, powf(10.0f, -3.0f * comb[0][k].buf.size() / (decay * rate)));
    float damp = std::max(0.0f, std::min(0.7f, 0.5f * (1.0f - hfRatio) + 0.25f));
    float lpCoef = 1.0f - hfGain;   // RoomHF: how much of the high band is removed
    size_t reflTap = (size_t)(reflDelay * rate);
    size_t lateTap = (size_t)((reflDelay + lateDelay) * rate);
    size_t n = pre.size();
    const float kSmooth = 1.0f / 2048.0f;
    for (int i = 0; i < frames; i++)
    {
      room += (tRoom - room) * kSmooth;
      refl += (tRefl - refl) * kSmooth;
      late += (tLate - late) * kSmooth;
      float x = in[i] * room;
      lpState += (x - lpState) * 0.25f;
      x = x - lpCoef * (x - lpState);
      pre[preI] = x;
      auto tap = [&](size_t d) { return pre[(preI + n - std::min(d, n - 1)) % n]; };
      // Early reflections: a few taps after the reflections delay.
      float e = (tap(reflTap) + tap(reflTap * 13 / 10) * 0.8f + tap(reflTap * 17 / 10) * 0.6f + tap(reflTap * 23 / 10) * 0.45f) * 0.35f;
      float lateIn = tap(lateTap) * 0.015f;
      preI = (preI + 1) % n;
      for (int s = 0; s < 2; s++)
      {
        float acc = 0;
        for (int k = 0; k < kCombs; k++) acc += comb[s][k].Process(lateIn, fb[k], damp);
        for (int k = 0; k < kAllpasses; k++) acc = ap[s][k].Process(acc);
        out[2 * i + s] += acc * late * 3.0f + (s ? -e : e) * refl;
      }
    }
  }
};

Reverb g_reverb;

// ---------------------------------------------------------------------------
// Mixing

// Gains for a channel: FMOD 3's model. Distance attenuation
// min / (min + rolloff * (dist - min)) beyond the minimum distance, no further
// attenuation beyond the maximum; pan from the direction in listener space.
void Gains(const Channel &c, float &gl, float &gr)
{
  float v = (c.mute ? 0.0f : c.vol / 255.0f) * (g_sfxMaster / 255.0f);
  float pan = c.pan < 0 ? 0.5f : c.pan / 255.0f;   // 0..1
  bool stereoPan = c.pan == CS_STEREOPAN;
  if (c.is3D && c.sample)
  {
    float d[3] = {c.p[0] - g_listener[0], c.p[1] - g_listener[1], c.p[2] - g_listener[2]};
    float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    float mn = c.sample->minDist > 0 ? c.sample->minDist : 1.0f;
    float mx = c.sample->maxDist;
    float dd = std::min(dist, mx);
    if (dd > mn) v *= mn / (mn + g_rolloff * (dd - mn));
    // right = up x forward (left-handed, as FMOD)
    float rx = g_up[1] * g_fwd[2] - g_up[2] * g_fwd[1];
    float ry = g_up[2] * g_fwd[0] - g_up[0] * g_fwd[2];
    float rz = g_up[0] * g_fwd[1] - g_up[1] * g_fwd[0];
    float rl = sqrtf(rx * rx + ry * ry + rz * rz);
    if (dist > 0.001f && rl > 0.0001f)
    {
      float side = (d[0] * rx + d[1] * ry + d[2] * rz) / (dist * rl);   // -1 left .. 1 right
      // Near the listener the direction matters less (no hard pan inside the head).
      float k = std::min(1.0f, dist / mn);
      pan = 0.5f + 0.5f * side * k * g_panSep;
    }
    else
      pan = 0.5f;
    stereoPan = false;
  }
  if (g_mono || stereoPan) { gl = gr = v; return; }
  // Constant-power pan, normalised so the centre is at full volume (FMOD's
  // software mixer plays a centred sound at the volume it was given).
  float a = pan * 1.5707963f;
  gl = v * cosf(a) * 1.41421356f;
  gr = v * sinf(a) * 1.41421356f;
  gl = std::min(gl, v);
  gr = std::min(gr, v);
}

// Doppler: frequency ratio from the velocities along the line between
// listener and source (both in metres per second; speed of sound 343 m/s).
// The game passes velocities only when its Doppler setting is on.
double Doppler(const Channel &c)
{
  if (!c.is3D) return 1.0;
  float d[3] = {c.p[0] - g_listener[0], c.p[1] - g_listener[1], c.p[2] - g_listener[2]};
  float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
  if (dist < 0.01f) return 1.0;
  float towards = (g_listenerVel[0] * d[0] + g_listenerVel[1] * d[1] + g_listenerVel[2] * d[2]) / dist;  // listener -> source
  float away = (c.vel[0] * d[0] + c.vel[1] * d[1] + c.vel[2] * d[2]) / dist;                            // source moving away
  const float kSound = 343.0f;
  towards = std::max(-kSound * 0.9f, std::min(kSound * 0.9f, towards));
  away = std::max(-kSound * 0.9f, std::min(kSound * 0.9f, away));
  double r = (kSound + towards) / (kSound + away);
  return std::max(0.5, std::min(2.0, r));
}

// Pulls up to 'frames' frames of a user stream's ring buffer (interleaved int16).
size_t RingTake(CS_STREAM *s, int16_t *dst, size_t frames)
{
  std::lock_guard<std::mutex> l(s->ringLock);
  int ch = s->userChannels;
  size_t avail = s->ringFill / ch;
  if (frames > avail) frames = avail;
  size_t cap = s->ring.size();
  for (size_t i = 0; i < frames * ch; i++)
  {
    dst[i] = s->ring[s->ringRead];
    s->ringRead = (s->ringRead + 1) % cap;
  }
  s->ringFill -= frames * ch;
  return frames;
}

void MixChannel(Channel &c, float *out, float *send, int frames)
{
  if (c.paused) return;
  float gl, gr;
  Gains(c, gl, gr);
  double step = (double)c.freq / g_rate;
  if (c.stream && c.stream->user)
  {
    // User stream: sample-accurate playback of what the feeder produced.
    CS_STREAM *s = c.stream;
    int ch = s->userChannels;
    std::vector<int16_t> tmp((size_t)frames * ch * 2 + 16);
    size_t need = (size_t)ceil(frames * step) + 1;
    if (need * ch > tmp.size()) tmp.resize(need * ch);
    size_t got = RingTake(s, tmp.data(), (size_t)(frames * step + 0.5));
    double p = 0;
    for (int i = 0; i < frames; i++)
    {
      size_t k = (size_t)p;
      if (k >= got) break;
      float l = tmp[k * ch], r = ch == 2 ? tmp[k * ch + 1] : l;
      out[2 * i] += l * gl;
      out[2 * i + 1] += r * gr;
      p += step;
    }
    return;
  }
  step *= Doppler(c);
  CS_SAMPLE *s = c.stream ? &c.stream->sample : c.sample;
  if (!s) { Free(c); return; }
  const PcmData &d = s->data;
  unsigned frames_ = d.frames();
  if (!frames_) { Free(c); return; }
  int ch = d.channels;
  bool loop = (c.loopMode & (CS_LOOP_NORMAL | CS_LOOP_BIDI)) != 0;
  double loopStart = s->loopStart, loopEnd = (double)s->loopEnd + 1;
  if (loopEnd <= loopStart) { loopStart = 0; loopEnd = frames_; }
  for (int i = 0; i < frames; i++)
  {
    if (loop && c.pos >= loopEnd) c.pos = loopStart + fmod(c.pos - loopStart, loopEnd - loopStart);
    if (c.pos >= frames_) { Free(c); return; }
    unsigned k = (unsigned)c.pos;
    float t = (float)(c.pos - k);
    unsigned k2 = k + 1 < frames_ ? k + 1 : (loop ? (unsigned)loopStart : k);
    float l = d.pcm[k * ch] * (1 - t) + d.pcm[k2 * ch] * t;
    float r = ch == 2 ? d.pcm[k * ch + 1] * (1 - t) + d.pcm[k2 * ch + 1] * t : l;
    out[2 * i] += l * gl;
    out[2 * i + 1] += r * gr;
    if (send) send[i] += (l * gl + r * gr) * 0.5f;
    c.pos += step;
  }
}

void AudioCallback(void *, Uint8 *stream, int len)
{
  Uint64 t0 = SDL_GetPerformanceCounter();
  int frames = len / 4;
  std::vector<float> mix((size_t)frames * 2, 0.0f), send((size_t)frames, 0.0f);
  {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    for (auto &c : g_ch)
      if (c.used) MixChannel(c, mix.data(), c.is3D ? send.data() : NULL, frames);
    g_reverb.Process(send.data(), mix.data(), frames);
  }
  int16_t *o = (int16_t *)stream;
  for (int i = 0; i < frames * 2; i++)
    o[i] = Clamp16((int)lrintf(mix[i]));
  double dt = (double)(SDL_GetPerformanceCounter() - t0) / SDL_GetPerformanceFrequency();
  g_cpu = (float)(dt / ((double)frames / g_rate) * 100.0);
}

// Feeds user streams: calls their callbacks outside the mixer's lock (the
// callbacks take the music system's own lock, which its thread may hold while
// calling into this library).
void Feeder()
{
  while (g_feederRun)
  {
    std::vector<CS_STREAM *> list;
    {
      std::lock_guard<std::mutex> l(g_streamsLock);
      for (auto *s : g_streams)
        if (s->user && s->playing && !s->closing)
        {
          s->inCallback = true;
          list.push_back(s);
        }
    }
    for (auto *s : list)
    {
      int ch = s->userChannels;
      int bytesPerFrame = ch * (s->user8bit ? 1 : 2);
      for (;;)
      {
        size_t space;
        {
          std::lock_guard<std::mutex> l(s->ringLock);
          space = s->ring.size() - s->ringFill;
        }
        int blockFrames = s->blockBytes / bytesPerFrame;
        if (blockFrames <= 0 || space < (size_t)blockFrames * ch || s->closing) break;
        std::vector<unsigned char> buf(s->blockBytes);
        signed char ok = s->callback(s, buf.data(), s->blockBytes, s->userdata);
        std::lock_guard<std::mutex> l(s->ringLock);
        for (int i = 0; i < blockFrames * ch; i++)
        {
          int16_t v = s->user8bit ? (int16_t)((buf[i] - 128) << 8) : ((int16_t *)buf.data())[i];
          s->ring[(s->ringRead + s->ringFill) % s->ring.size()] = v;
          s->ringFill++;
        }
        if (!ok) break;
      }
      s->inCallback = false;
    }
    SDL_Delay(5);
  }
}

} // namespace

// ---------------------------------------------------------------------------
// API

EXPORT signed char F_API CS_SetOutput(int) { return 1; }
EXPORT signed char F_API CS_SetDriver(int) { return 1; }
EXPORT signed char F_API CS_SetMixer(int) { return 1; }
EXPORT signed char F_API CS_SetBufferSize(int) { return 1; }
EXPORT signed char F_API CS_SetHWND(void *) { return 1; }
EXPORT signed char F_API CS_SetMinHardwareChannels(int) { return 1; }
EXPORT signed char F_API CS_SetMaxHardwareChannels(int) { return 1; }
EXPORT signed char F_API CS_SetMemorySystem(void *, int, CS_ALLOCCALLBACK, CS_REALLOCCALLBACK, CS_FREECALLBACK) { return 1; }
EXPORT float F_API CS_GetVersion() { return CS_VERSION; }
EXPORT int F_API CS_GetDriver() { return 0; }
EXPORT int F_API CS_GetMixer() { return 0; }
EXPORT int F_API CS_GetNumDrivers() { return 1; }
EXPORT const char *F_API CS_GetDriverName(int) { return "SDL2 audio (Linux port software mixer)"; }
EXPORT signed char F_API CS_GetDriverCaps(int, unsigned int *caps) { if (caps) *caps = 0; return 1; }
EXPORT int F_API CS_GetOutputRate() { return g_rate; }
EXPORT int F_API CS_GetMaxChannels() { return kMaxChannels; }
EXPORT int F_API CS_GetNumHardwareChannels() { return 0; }
EXPORT float F_API CS_GetCPUUsage() { return g_cpu; }
EXPORT void F_API CS_GetMemoryStats(unsigned int *cur, unsigned int *mx) { if (cur) *cur = 0; if (mx) *mx = 0; }
EXPORT void F_API CS_SetPanSeperation(float s) { g_panSep = s; }
EXPORT void F_API CS_Update() {}
EXPORT signed char F_API CS_Reverb_SetProperties(const CS_REVERB_PROPERTIES *p)
{
  if (!p) return 0;
  std::lock_guard<std::recursive_mutex> l(g_lock);
  g_reverb.Set(*p);
  return 1;
}
EXPORT int F_API CS_FX_Enable(int, unsigned int) { return -1; }
EXPORT signed char F_API CS_FX_SetParamEQ(int, float, float, float) { return 0; }

EXPORT void F_API CS_File_SetCallbacks(CS_OPENCALLBACK o, CS_CLOSECALLBACK c, CS_READCALLBACK r, CS_SEEKCALLBACK s, CS_TELLCALLBACK t)
{
  g_open = o; g_close = c; g_read = r; g_seek = s; g_tell = t;
}

EXPORT signed char F_API CS_Init(int mixrate, int, unsigned int)
{
  if (g_init) return 1;
  if (!SDL_WasInit(SDL_INIT_AUDIO) && SDL_InitSubSystem(SDL_INIT_AUDIO) != 0)
  {
    fprintf(stderr, "crysound: SDL audio: %s\n", SDL_GetError());
    return 0;
  }
  SDL_AudioSpec want, have;
  SDL_zero(want);
  want.freq = mixrate > 0 ? mixrate : 44100;
  want.format = AUDIO_S16SYS;
  want.channels = 2;
  want.samples = 1024;
  want.callback = AudioCallback;
  g_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
  if (!g_dev)
  {
    fprintf(stderr, "crysound: cannot open an audio device: %s\n", SDL_GetError());
    return 0;
  }
  g_rate = have.freq;
  {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_reverb.Build(g_rate, 7.5f);
  }
  g_init = true;
  g_feederRun = true;
  g_feeder = std::thread(Feeder);
  SDL_PauseAudioDevice(g_dev, 0);
  return 1;
}

EXPORT void F_API CS_Close()
{
  if (!g_init) return;
  StopFeeder();
  SDL_CloseAudioDevice(g_dev);
  g_dev = 0;
  std::lock_guard<std::recursive_mutex> l(g_lock);
  for (auto &c : g_ch) if (c.used) Free(c);
  g_init = false;
}

EXPORT void F_API CS_SetSpeakerMode(unsigned int mode) { g_mono = mode == CS_SPEAKERMODE_MONO; }
EXPORT void F_API CS_SetSFXMasterVolume(int v) { g_sfxMaster = v < 0 ? 0 : v > 255 ? 255 : v; }
EXPORT void F_API CS_3D_SetRolloffFactor(float f) { g_rolloff = f; }

EXPORT void F_API CS_3D_Listener_SetAttributes(const float *pos, const float *vel, float fx, float fy, float fz, float tx, float ty, float tz)
{
  std::lock_guard<std::recursive_mutex> l(g_lock);
  if (pos) memcpy(g_listener, pos, sizeof(g_listener));
  if (vel) memcpy(g_listenerVel, vel, sizeof(g_listenerVel));
  g_fwd[0] = fx; g_fwd[1] = fy; g_fwd[2] = fz;
  g_up[0] = tx; g_up[1] = ty; g_up[2] = tz;
}

EXPORT int F_API CS_GetChannelsPlaying()
{
  std::lock_guard<std::recursive_mutex> l(g_lock);
  int n = 0;
  for (auto &c : g_ch) if (c.used && !c.paused) n++;
  return n;
}

// Samples ------------------------------------------------------------------

EXPORT CS_SAMPLE *F_API CS_Sample_Load(int, const char *nameOrData, unsigned int mode, int offset, int length)
{
  std::vector<unsigned char> file;
  const unsigned char *d;
  size_t len;
  if (mode & CS_LOADMEMORY)
  {
    if (!nameOrData || length <= 0) return NULL;
    d = (const unsigned char *)nameOrData + offset;
    len = (size_t)length;
  }
  else
  {
    if (!ReadFile(nameOrData, file)) return NULL;
    if ((size_t)offset >= file.size()) return NULL;
    d = file.data() + offset;
    len = length > 0 ? std::min((size_t)length, file.size() - offset) : file.size() - offset;
  }
  CS_SAMPLE *s = new CS_SAMPLE;
  if (!Decode(d, len, mode, *s))
  {
    delete s;
    return NULL;
  }
  return s;
}

EXPORT void F_API CS_Sample_Free(CS_SAMPLE *s)
{
  if (!s) return;
  {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    for (auto &c : g_ch) if (c.used && c.sample == s) Free(c);
  }
  delete s;
}

EXPORT signed char F_API CS_Sample_SetMode(CS_SAMPLE *s, unsigned int mode)
{
  if (!s) return 0;
  std::lock_guard<std::recursive_mutex> l(g_lock);
  // Only loop and 2D/3D flags can change after loading.
  unsigned keep = CS_LOOP_OFF | CS_LOOP_NORMAL | CS_LOOP_BIDI | CS_HW3D | CS_2D;
  s->mode = (s->mode & ~keep) | (mode & keep);
  return 1;
}

EXPORT signed char F_API CS_Sample_SetLoopPoints(CS_SAMPLE *s, int a, int b)
{
  if (!s || a < 0 || b < a) return 0;
  std::lock_guard<std::recursive_mutex> l(g_lock);
  s->loopStart = (unsigned)a;
  s->loopEnd = (unsigned)b;
  return 1;
}

EXPORT signed char F_API CS_Sample_SetDefaults(CS_SAMPLE *s, int freq, int vol, int pan, int pri)
{
  if (!s) return 0;
  if (freq >= 0) s->defFreq = freq;
  if (vol >= 0) s->defVol = vol;
  if (pan >= 0 || pan == CS_STEREOPAN) s->defPan = pan;
  if (pri >= 0) s->defPri = pri;
  return 1;
}

EXPORT signed char F_API CS_Sample_GetDefaults(CS_SAMPLE *s, int *freq, int *vol, int *pan, int *pri)
{
  if (!s) return 0;
  if (freq) *freq = s->defFreq;
  if (vol) *vol = s->defVol;
  if (pan) *pan = s->defPan;
  if (pri) *pri = s->defPri;
  return 1;
}

EXPORT signed char F_API CS_Sample_SetMinMaxDistance(CS_SAMPLE *s, float mn, float mx)
{
  if (!s) return 0;
  s->minDist = mn;
  s->maxDist = mx;
  return 1;
}

EXPORT unsigned int F_API CS_Sample_GetLength(CS_SAMPLE *s) { return s ? s->data.frames() : 0; }

static bool Is3D(unsigned mode) { return (mode & CS_HW3D) && !(mode & CS_2D); }

EXPORT int F_API CS_PlaySoundEx(int channel, CS_SAMPLE *s, CS_DSPUNIT *, signed char paused)
{
  if (!s || !g_init) return -1;
  std::lock_guard<std::recursive_mutex> l(g_lock);
  int i = Alloc(channel, s->defPri);
  if (i < 0) return -1;
  Channel &c = g_ch[i];
  c.used = true;
  c.sample = s;
  c.stream = NULL;
  c.pos = 0;
  c.freq = s->defFreq;
  c.vol = s->defVol;
  c.pan = s->defPan;
  c.mute = false;
  c.paused = paused != 0;
  c.loopMode = s->mode & (CS_LOOP_OFF | CS_LOOP_NORMAL | CS_LOOP_BIDI);
  c.is3D = Is3D(s->mode);
  c.priority = s->defPri;
  memcpy(c.p, g_listener, sizeof(c.p));
  memset(c.vel, 0, sizeof(c.vel));
  return Handle(i);
}

EXPORT signed char F_API CS_StopSound(int ch) { return ForChannels(ch, [](Channel &c) { Free(c); }); }
EXPORT signed char F_API CS_SetFrequency(int ch, int f) { return ForChannels(ch, [f](Channel &c) { if (f > 0) c.freq = f; }); }
EXPORT signed char F_API CS_SetVolume(int ch, int v) { return ForChannels(ch, [v](Channel &c) { c.vol = v < 0 ? 0 : v > 255 ? 255 : v; }); }
EXPORT signed char F_API CS_SetPan(int ch, int p) { return ForChannels(ch, [p](Channel &c) { c.pan = p == CS_STEREOPAN ? p : (p < 0 ? 0 : p > 255 ? 255 : p); }); }
EXPORT signed char F_API CS_SetMute(int ch, signed char m) { return ForChannels(ch, [m](Channel &c) { c.mute = m != 0; }); }
EXPORT signed char F_API CS_SetPriority(int ch, int p) { return ForChannels(ch, [p](Channel &c) { c.priority = p; }); }
EXPORT signed char F_API CS_SetPaused(int ch, signed char p) { return ForChannels(ch, [p](Channel &c) { c.paused = p != 0; }); }
EXPORT signed char F_API CS_SetLoopMode(int ch, unsigned int m) { return ForChannels(ch, [m](Channel &c) { c.loopMode = m; }); }
EXPORT signed char F_API CS_SetCurrentPosition(int ch, unsigned int off) { return ForChannels(ch, [off](Channel &c) { c.pos = off; }); }

EXPORT signed char F_API CS_IsPlaying(int ch)
{
  std::lock_guard<std::recursive_mutex> l(g_lock);
  return Get(ch) != NULL;
}

EXPORT unsigned int F_API CS_GetCurrentPosition(int ch)
{
  std::lock_guard<std::recursive_mutex> l(g_lock);
  Channel *c = Get(ch);
  return c ? (unsigned)c->pos : 0;
}

EXPORT signed char F_API CS_3D_SetAttributes(int ch, const float *pos, const float *vel)
{
  return ForChannels(ch, [pos, vel](Channel &c) {
    if (pos) memcpy(c.p, pos, sizeof(c.p));
    if (vel) memcpy(c.vel, vel, sizeof(c.vel));
  });
}

// Streams ------------------------------------------------------------------

EXPORT CS_STREAM *F_API CS_Stream_Open(const char *nameOrData, unsigned int mode, int offset, int length)
{
  CS_SAMPLE *s = CS_Sample_Load(CS_UNMANAGED, nameOrData, mode, offset, length);
  if (!s) return NULL;
  CS_STREAM *st = new CS_STREAM;
  st->sample.data.pcm.swap(s->data.pcm);
  st->sample.data.channels = s->data.channels;
  st->sample.data.freq = s->data.freq;
  st->sample.mode = s->mode;
  st->sample.loopStart = s->loopStart;
  st->sample.loopEnd = s->loopEnd;
  st->sample.defFreq = s->defFreq;
  delete s;
  std::lock_guard<std::mutex> l(g_streamsLock);
  g_streams.push_back(st);
  return st;
}

EXPORT CS_STREAM *F_API CS_Stream_Create(CS_STREAMCALLBACK cb, int length, unsigned int mode, int rate, void *userdata)
{
  if (!cb || length <= 0) return NULL;
  CS_STREAM *st = new CS_STREAM;
  st->user = true;
  st->callback = cb;
  st->userdata = userdata;
  st->blockBytes = length;
  st->userChannels = (mode & CS_MONO) ? 1 : 2;
  st->user8bit = (mode & CS_8BITS) != 0;
  st->sample.data.freq = rate > 0 ? rate : 44100;
  st->sample.defFreq = st->sample.data.freq;
  st->sample.mode = mode;
  // Room for three blocks, like FMOD's double buffering plus slack.
  int frames = length / (st->userChannels * (st->user8bit ? 1 : 2));
  st->ring.resize((size_t)frames * st->userChannels * 3);
  std::lock_guard<std::mutex> l(g_streamsLock);
  g_streams.push_back(st);
  return st;
}

static int PlayStream(int channel, CS_STREAM *st, bool paused)
{
  if (!st || !g_init) return -1;
  std::lock_guard<std::recursive_mutex> l(g_lock);
  if (Channel *old = Get(st->channel)) Free(*old);
  int i = Alloc(channel, 256);
  if (i < 0) return -1;
  Channel &c = g_ch[i];
  c.used = true;
  c.sample = NULL;
  c.stream = st;
  c.pos = 0;
  c.freq = st->sample.defFreq;
  c.vol = 255;
  c.pan = CS_STEREOPAN;
  c.mute = false;
  c.paused = paused;
  c.loopMode = st->sample.mode & (CS_LOOP_OFF | CS_LOOP_NORMAL | CS_LOOP_BIDI);
  c.is3D = false;
  c.priority = 256;
  st->channel = Handle(i);
  st->playing = true;
  return st->channel;
}

EXPORT int F_API CS_Stream_Play(int channel, CS_STREAM *st) { return PlayStream(channel, st, false); }
EXPORT int F_API CS_Stream_PlayEx(int channel, CS_STREAM *st, CS_DSPUNIT *, signed char paused) { return PlayStream(channel, st, paused != 0); }

EXPORT signed char F_API CS_Stream_Stop(CS_STREAM *st)
{
  if (!st) return 0;
  std::lock_guard<std::recursive_mutex> l(g_lock);
  if (Channel *c = Get(st->channel)) Free(*c);
  st->playing = false;
  st->channel = -1;
  return 1;
}

EXPORT signed char F_API CS_Stream_Close(CS_STREAM *st)
{
  if (!st) return 0;
  CS_Stream_Stop(st);
  st->closing = true;
  {
    std::lock_guard<std::mutex> l(g_streamsLock);
    for (size_t i = 0; i < g_streams.size(); i++)
      if (g_streams[i] == st) { g_streams.erase(g_streams.begin() + i); break; }
  }
  // Wait (briefly) for a callback in progress, as FMOD does.
  for (int i = 0; i < 200 && st->inCallback; i++) SDL_Delay(1);
  if (!st->inCallback) delete st;   // otherwise leaked rather than freed under the feeder
  return 1;
}

static int StreamFreq(CS_STREAM *st) { return st->sample.data.freq > 0 ? st->sample.data.freq : 44100; }

EXPORT signed char F_API CS_Stream_SetPosition(CS_STREAM *st, unsigned int pos)
{
  if (!st || st->user) return 0;
  std::lock_guard<std::recursive_mutex> l(g_lock);
  if (Channel *c = Get(st->channel)) c->pos = pos / (2.0 * st->sample.data.channels);
  return 1;
}

EXPORT unsigned int F_API CS_Stream_GetPosition(CS_STREAM *st)
{
  if (!st || st->user) return 0;
  std::lock_guard<std::recursive_mutex> l(g_lock);
  Channel *c = Get(st->channel);
  return c ? (unsigned)(c->pos * 2 * st->sample.data.channels) : 0;
}

EXPORT signed char F_API CS_Stream_SetTime(CS_STREAM *st, int ms)
{
  if (!st || st->user) return 0;
  std::lock_guard<std::recursive_mutex> l(g_lock);
  if (Channel *c = Get(st->channel)) c->pos = (double)ms * StreamFreq(st) / 1000.0;
  return 1;
}

EXPORT int F_API CS_Stream_GetTime(CS_STREAM *st)
{
  if (!st || st->user) return 0;
  std::lock_guard<std::recursive_mutex> l(g_lock);
  Channel *c = Get(st->channel);
  return c ? (int)(c->pos * 1000.0 / StreamFreq(st)) : 0;
}

EXPORT int F_API CS_Stream_GetLength(CS_STREAM *st)
{
  return st && !st->user ? (int)(st->sample.data.pcm.size() * 2) : 0;
}

EXPORT int F_API CS_Stream_GetLengthMs(CS_STREAM *st)
{
  return st && !st->user ? (int)((double)st->sample.data.frames() * 1000.0 / StreamFreq(st)) : 0;
}

// DSP ----------------------------------------------------------------------
// The game uses only CS_DSP_MixBuffers; units are accepted for completeness.

EXPORT CS_DSPUNIT *F_API CS_DSP_Create(CS_DSPCALLBACK cb, int priority, void *userdata)
{
  return new CS_DSPUNIT{cb, priority, userdata, false};
}
EXPORT void F_API CS_DSP_Free(CS_DSPUNIT *u)
{
  if (u != &g_clearUnit && u != &g_sfxUnit && u != &g_musicUnit && u != &g_clipUnit) delete u;
}
EXPORT void F_API CS_DSP_SetActive(CS_DSPUNIT *u, signed char a) { if (u) u->active = a != 0; }
EXPORT CS_DSPUNIT *F_API CS_DSP_GetClearUnit() { return &g_clearUnit; }
EXPORT CS_DSPUNIT *F_API CS_DSP_GetSFXUnit() { return &g_sfxUnit; }
EXPORT CS_DSPUNIT *F_API CS_DSP_GetMusicUnit() { return &g_musicUnit; }
EXPORT CS_DSPUNIT *F_API CS_DSP_GetClipAndCopyUnit() { return &g_clipUnit; }

// Mixes 'len' frames of src (at 'freq') into dest (at the output rate),
// with volume 0-255 and pan 0-255 (CS_STEREOPAN: both sides).
EXPORT signed char F_API CS_DSP_MixBuffers(void *dest, void *src, int len, int freq, int vol, int pan, unsigned int mode)
{
  if (!dest || !src || len <= 0) return 0;
  int ch = (mode & CS_MONO) ? 1 : 2;
  bool b8 = (mode & CS_8BITS) != 0;
  float v = (vol < 0 ? 0 : vol > 255 ? 255 : vol) / 255.0f;
  float gl = v, gr = v;
  if (pan != CS_STEREOPAN && pan >= 0)
  {
    float a = (pan / 255.0f) * 1.5707963f;
    gl = std::min(v, v * cosf(a) * 1.41421356f);
    gr = std::min(v, v * sinf(a) * 1.41421356f);
  }
  double step = freq > 0 ? (double)freq / g_rate : 1.0;
  int16_t *d = (int16_t *)dest;
  int outFrames = (int)(len / step);
  for (int i = 0; i < outFrames; i++)
  {
    int k = (int)(i * step);
    if (k >= len) break;
    float l, r;
    if (b8)
    {
      const unsigned char *s = (const unsigned char *)src;
      l = (float)((s[k * ch] - 128) << 8);
      r = ch == 2 ? (float)((s[k * ch + 1] - 128) << 8) : l;
    }
    else
    {
      const int16_t *s = (const int16_t *)src;
      l = s[k * ch];
      r = ch == 2 ? s[k * ch + 1] : l;
    }
    d[2 * i] = Clamp16((int)lrintf(d[2 * i] + l * gl));
    d[2 * i + 1] = Clamp16((int)lrintf(d[2 * i + 1] + r * gr));
  }
  return 1;
}
