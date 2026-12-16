////////////////////////////////////////////////////////////////////////////
//  Far Cry Linux port: the Bink video functions the game's video panel uses
//  (CryGame/UIVideoPanel.cpp), implemented on FFmpeg, which decodes Bink
//  video and audio. Files are read through the game's file system (CryPak),
//  so videos inside .pak archives work too. The soundtrack plays through an
//  SDL audio device of its own, as Bink played through DirectSound.
////////////////////////////////////////////////////////////////////////////
#include "fc_bink.h"
#include <ISystem.h>
#include <ICryPak.h>
#include <SDL.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include <algorithm>

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
}

struct FcBinkPlayer
{
  BINK b;
  FILE *file = NULL;
  ICryPak *pak = NULL;
  AVIOContext *avio = NULL;
  AVFormatContext *fmt = NULL;
  int vStream = -1, aStream = -1;
  AVCodecContext *vdec = NULL, *adec = NULL;
  AVFrame *frame = NULL, *shown = NULL;
  AVPacket *pkt = NULL;
  SwsContext *sws = NULL;
  SwrContext *swr = NULL;
  int swrRate = 0;
  double fps = 30.0;
  Uint64 start = 0, pausedAt = 0;
  bool started = false, paused = false, eof = false, haveFrame = false;
  SDL_AudioDeviceID dev = 0;
  int audioRate = 0;
  float volume = 1.0f, pan = 0.5f;
  bool soundOn = true, videoOn = true;
};

namespace
{
std::string g_error;
bool g_useSound = true;
unsigned long g_track = 0;

int PakRead(void *opaque, uint8_t *buf, int size)
{
  FcBinkPlayer *p = (FcBinkPlayer *)opaque;
  size_t n = p->pak->FRead(buf, 1, (size_t)size, p->file);
  return n > 0 ? (int)n : AVERROR_EOF;
}

int64_t PakSeek(void *opaque, int64_t offset, int whence)
{
  FcBinkPlayer *p = (FcBinkPlayer *)opaque;
  if (whence == AVSEEK_SIZE)
  {
    long cur = p->pak->FTell(p->file);
    p->pak->FSeek(p->file, 0, SEEK_END);
    long size = p->pak->FTell(p->file);
    p->pak->FSeek(p->file, cur, SEEK_SET);
    return size;
  }
  whence &= ~AVSEEK_FORCE;
  if (p->pak->FSeek(p->file, (long)offset, whence) != 0) return -1;
  return p->pak->FTell(p->file);
}

AVCodecContext *OpenDecoder(AVStream *st)
{
  const AVCodec *codec = avcodec_find_decoder(st->codecpar->codec_id);
  if (!codec) return NULL;
  AVCodecContext *c = avcodec_alloc_context3(codec);
  if (!c) return NULL;
  if (avcodec_parameters_to_context(c, st->codecpar) < 0 || avcodec_open2(c, codec, NULL) < 0)
  {
    avcodec_free_context(&c);
    return NULL;
  }
  return c;
}

Uint64 Now() { return SDL_GetTicks64(); }

// Decoded audio frame -> interleaved s16 stereo at the decoder's rate, queued.
void QueueAudio(FcBinkPlayer *p, AVFrame *f)
{
  if (!p->dev || !p->soundOn) return;
  if (!p->swr || p->swrRate != f->sample_rate)
  {
    swr_free(&p->swr);
    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    if (swr_alloc_set_opts2(&p->swr, &stereo, AV_SAMPLE_FMT_S16, p->audioRate, &f->ch_layout,
                            (AVSampleFormat)f->format, f->sample_rate, 0, NULL) < 0 || swr_init(p->swr) < 0)
    {
      swr_free(&p->swr);
      return;
    }
    p->swrRate = f->sample_rate;
  }
  int outMax = swr_get_out_samples(p->swr, f->nb_samples);
  std::vector<int16_t> out((size_t)std::max(outMax, 0) * 2 + 64);
  uint8_t *o = (uint8_t *)out.data();
  int n = swr_convert(p->swr, &o, outMax, (const uint8_t **)f->extended_data, f->nb_samples);
  if (n <= 0) return;
  float gl = p->volume * std::min(1.0f, 2.0f * (1.0f - p->pan));
  float gr = p->volume * std::min(1.0f, 2.0f * p->pan);
  for (int i = 0; i < n; i++)
  {
    int l = (int)(out[2 * i] * gl), r = (int)(out[2 * i + 1] * gr);
    out[2 * i] = (int16_t)std::max(-32768, std::min(32767, l));
    out[2 * i + 1] = (int16_t)std::max(-32768, std::min(32767, r));
  }
  SDL_QueueAudio(p->dev, out.data(), (Uint32)n * 4);
}

// Reads packets until a video frame is decoded (audio on the way is queued).
bool DecodeVideoFrame(FcBinkPlayer *p)
{
  for (;;)
  {
    int r = avcodec_receive_frame(p->vdec, p->frame);
    if (r == 0)
    {
      av_frame_unref(p->shown);
      av_frame_move_ref(p->shown, p->frame);
      p->haveFrame = true;
      return true;
    }
    if (r == AVERROR_EOF) return false;
    if (p->eof)
    {
      avcodec_send_packet(p->vdec, NULL);
      continue;
    }
    if (av_read_frame(p->fmt, p->pkt) < 0)
    {
      p->eof = true;
      continue;
    }
    if (p->pkt->stream_index == p->vStream)
      avcodec_send_packet(p->vdec, p->pkt);
    else if (p->pkt->stream_index == p->aStream && p->adec)
    {
      if (avcodec_send_packet(p->adec, p->pkt) == 0)
        while (avcodec_receive_frame(p->adec, p->frame) == 0)
        {
          QueueAudio(p, p->frame);
          av_frame_unref(p->frame);
        }
    }
    av_packet_unref(p->pkt);
  }
}

void Rewind(FcBinkPlayer *p)
{
  av_seek_frame(p->fmt, p->vStream, 0, AVSEEK_FLAG_BACKWARD);
  avcodec_flush_buffers(p->vdec);
  if (p->adec) avcodec_flush_buffers(p->adec);
  p->eof = false;
  p->b.FrameNum = 1;
  p->start = Now();
  if (p->dev) SDL_ClearQueuedAudio(p->dev);
}

void Free(FcBinkPlayer *p)
{
  if (p->dev) SDL_CloseAudioDevice(p->dev);
  sws_freeContext(p->sws);
  swr_free(&p->swr);
  av_frame_free(&p->frame);
  av_frame_free(&p->shown);
  av_packet_free(&p->pkt);
  avcodec_free_context(&p->vdec);
  avcodec_free_context(&p->adec);
  if (p->fmt) avformat_close_input(&p->fmt);
  if (p->avio)
  {
    av_freep(&p->avio->buffer);
    avio_context_free(&p->avio);
  }
  if (p->file) p->pak->FClose(p->file);
  delete p;
}
} // namespace

HBINK BinkOpen(const char *name, unsigned int flags)
{
  if (!name || (flags & BINKFROMMEMORY))
  {
    g_error = "Bink: opening from memory (the Bink logo) is not supported";
    return NULL;
  }
  ISystem *sys = GetISystem();
  if (!sys || !sys->GetIPak())
  {
    g_error = "Bink: no file system";
    return NULL;
  }
  FcBinkPlayer *p = new FcBinkPlayer;
  p->pak = sys->GetIPak();
  p->file = p->pak->FOpen(name, "rb");
  if (!p->file)
  {
    g_error = std::string("Bink: cannot open ") + name;
    delete p;
    return NULL;
  }
  const int kBuf = 65536;
  unsigned char *buf = (unsigned char *)av_malloc(kBuf);
  p->avio = avio_alloc_context(buf, kBuf, 0, p, PakRead, NULL, PakSeek);
  p->fmt = avformat_alloc_context();
  p->fmt->pb = p->avio;
  if (avformat_open_input(&p->fmt, name, NULL, NULL) < 0 || avformat_find_stream_info(p->fmt, NULL) < 0)
  {
    g_error = std::string("Bink: not a video FFmpeg can read: ") + name;
    p->fmt = NULL;   // freed by avformat_open_input on failure
    Free(p);
    return NULL;
  }
  p->vStream = av_find_best_stream(p->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
  if (p->vStream < 0 || !(p->vdec = OpenDecoder(p->fmt->streams[p->vStream])))
  {
    g_error = std::string("Bink: no video stream in ") + name;
    Free(p);
    return NULL;
  }
  // Sound track: the one chosen with BinkSetSoundTrack, if sound is wanted.
  if ((flags & BINKSNDTRACK) && g_useSound)
  {
    int seen = 0;
    for (unsigned i = 0; i < p->fmt->nb_streams; i++)
      if (p->fmt->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO && (unsigned long)seen++ == g_track)
        p->aStream = (int)i;
    if (p->aStream >= 0 && (p->adec = OpenDecoder(p->fmt->streams[p->aStream])) != NULL)
    {
      if (!SDL_WasInit(SDL_INIT_AUDIO)) SDL_InitSubSystem(SDL_INIT_AUDIO);
      SDL_AudioSpec want, have;
      SDL_zero(want);
      want.freq = p->adec->sample_rate > 0 ? p->adec->sample_rate : 44100;
      want.format = AUDIO_S16SYS;
      want.channels = 2;
      want.samples = 2048;
      p->dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
      p->audioRate = have.freq;
      if (p->dev) SDL_PauseAudioDevice(p->dev, 1);   // starts with the first frame
    }
  }
  AVStream *vs = p->fmt->streams[p->vStream];
  AVRational fr = vs->avg_frame_rate.num ? vs->avg_frame_rate : vs->r_frame_rate;
  if (fr.num > 0 && fr.den > 0) p->fps = av_q2d(fr);
  p->b.Width = (unsigned long)p->vdec->width;
  p->b.Height = (unsigned long)p->vdec->height;
  p->b.Frames = vs->nb_frames > 0 ? (unsigned long)vs->nb_frames
                                  : (unsigned long)std::max(1.0, (double)p->fmt->duration / AV_TIME_BASE * p->fps);
  p->b.FrameNum = 1;
  p->b.player = p;
  p->frame = av_frame_alloc();
  p->shown = av_frame_alloc();
  p->pkt = av_packet_alloc();
  return &p->b;
}

void BinkClose(HBINK b)
{
  if (b && b->player) Free(b->player);
}

char *BinkGetError() { return (char *)g_error.c_str(); }

// Non-zero while it is not yet time for the current frame.
int BinkWait(HBINK b)
{
  if (!b) return 1;
  FcBinkPlayer *p = b->player;
  if (p->paused) return 1;
  if (!p->started) return 0;
  double due = (double)(b->FrameNum - 1) / p->fps * 1000.0;
  return (double)(Now() - p->start) < due ? 1 : 0;
}

int BinkDoFrame(HBINK b)
{
  if (!b) return 0;
  FcBinkPlayer *p = b->player;
  if (!p->started)
  {
    p->started = true;
    p->start = Now();
    if (p->dev && !p->paused) SDL_PauseAudioDevice(p->dev, 0);
  }
  return DecodeVideoFrame(p) ? 1 : 0;
}

void BinkNextFrame(HBINK b)
{
  if (!b) return;
  FcBinkPlayer *p = b->player;
  if (b->FrameNum >= b->Frames)
    Rewind(p);   // looping videos start over
  else
    b->FrameNum++;
}

int BinkCopyToBuffer(HBINK b, void *dest, int pitch, unsigned int destHeight, unsigned int x, unsigned int y, unsigned int)
{
  if (!b || !dest) return 1;
  FcBinkPlayer *p = b->player;
  if (!p->haveFrame || !p->videoOn) return 1;
  AVFrame *f = p->shown;
  p->sws = sws_getCachedContext(p->sws, f->width, f->height, (AVPixelFormat)f->format, f->width, f->height,
                                AV_PIX_FMT_BGRA, SWS_BILINEAR, NULL, NULL, NULL);
  if (!p->sws) return 1;
  int h = std::min<int>(f->height, (int)destHeight - (int)y);
  if (h <= 0) return 1;
  uint8_t *dst[4] = {(uint8_t *)dest + (size_t)y * pitch + (size_t)x * 4, NULL, NULL, NULL};
  int dstStride[4] = {pitch, 0, 0, 0};
  sws_scale(p->sws, f->data, f->linesize, 0, h, dst, dstStride);
  // Opaque: the panel draws the texture as a plain image.
  for (int row = 0; row < h; row++)
  {
    uint8_t *px = dst[0] + (size_t)row * pitch;
    for (int i = 0; i < f->width; i++) px[i * 4 + 3] = 255;
  }
  return 0;
}

int BinkPause(HBINK b, int pause)
{
  if (!b) return 0;
  FcBinkPlayer *p = b->player;
  bool want = pause != 0;
  if (want == p->paused) return pause;
  p->paused = want;
  if (want)
    p->pausedAt = Now();
  else if (p->started)
    p->start += Now() - p->pausedAt;   // the video continues where it stopped
  if (p->dev && p->started) SDL_PauseAudioDevice(p->dev, want ? 1 : 0);
  return pause;
}

void BinkSetSoundTrack(unsigned int count, unsigned long *tracks)
{
  g_useSound = count > 0;
  g_track = (count > 0 && tracks) ? tracks[0] : 0;
}

void BinkSetVolume(HBINK b, unsigned int, int volume)
{
  if (b) b->player->volume = std::max(0, std::min(65536, volume)) / 32768.0f;
}

void BinkSetPan(HBINK b, unsigned int, int pan)
{
  if (b) b->player->pan = std::max(0, std::min(65536, pan)) / 65536.0f;
}

void BinkSetFrameRate(unsigned int, unsigned int) {}   // the file's own rate is used

int BinkSetSoundOnOff(HBINK b, int on)
{
  if (!b) return 0;
  b->player->soundOn = on != 0;
  if (!on && b->player->dev) SDL_ClearQueuedAudio(b->player->dev);
  return on;
}

int BinkSetVideoOnOff(HBINK b, int on)
{
  if (!b) return 0;
  b->player->videoOn = on != 0;
  return on;
}

void *BinkLogoAddress() { return NULL; }
int BinkSoundUseDirectSound(void *) { return 1; }
int BinkSoundUseWaveOut() { return 1; }
