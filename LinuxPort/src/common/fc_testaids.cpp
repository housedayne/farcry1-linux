// Linux port: see fc_testaids.h.
#include "fc_testaids.h"
#include <ISystem.h>
#include <IConsole.h>
#include <ILog.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <vector>
#include <zlib.h>

namespace
{
  struct Settings
  {
    std::vector<int> shots;
    std::string shotDir;
    int quitAfter = 0;
    int execFrame = -1;
    std::string execCmds;
    Settings()
    {
      if (const char *s = getenv("FC_SCREENSHOT_FRAMES"))
        for (const char *p = s; *p; )
        {
          int n = atoi(p);
          if (n > 0) shots.push_back(n);
          while (*p && *p != ',') p++;
          if (*p == ',') p++;
        }
      if (const char *s = getenv("FC_SCREENSHOT_DIR")) shotDir = s;
      if (const char *s = getenv("FC_QUIT_AFTER_FRAMES")) quitAfter = atoi(s);
      if (const char *s = getenv("FC_EXEC"))
        if (const char *c = strchr(s, ':')) { execFrame = atoi(s); execCmds = c + 1; }
    }
  };
  Settings &Get() { static Settings s; return s; }

  void PutU32(std::vector<unsigned char> &v, uint32_t x)
  {
    v.push_back((unsigned char)(x >> 24)); v.push_back((unsigned char)(x >> 16));
    v.push_back((unsigned char)(x >> 8));  v.push_back((unsigned char)x);
  }
  void PutChunk(FILE *f, const char *type, const std::vector<unsigned char> &data)
  {
    std::vector<unsigned char> b;
    PutU32(b, (uint32_t)data.size());
    b.insert(b.end(), type, type + 4);
    b.insert(b.end(), data.begin(), data.end());
    uLong crc = crc32(0, b.data() + 4, (uInt)(b.size() - 4));
    PutU32(b, (uint32_t)crc);
    fwrite(b.data(), 1, b.size(), f);
  }
}

std::string FcTestAids::ShotPath(int frame)
{
  for (int n : Get().shots)
    if (n == frame)
    {
      const std::string &d = Get().shotDir;
      char name[64];
      snprintf(name, sizeof(name), "frame_%05d.png", frame);
      return d.empty() ? std::string(name) : d + "/" + name;
    }
  return std::string();
}

void FcTestAids::AfterPresent(int frame, ISystem *system, const char *rendererName)
{
  Settings &s = Get();
  if (frame == s.execFrame && system && system->GetIConsole())
  {
    size_t start = 0;
    while (start <= s.execCmds.size())
    {
      size_t end = s.execCmds.find(';', start);
      if (end == std::string::npos) end = s.execCmds.size();
      std::string c = s.execCmds.substr(start, end - start);
      if (!c.empty())
      {
        fprintf(stderr, "[%s] exec: %s\n", rendererName, c.c_str());
        system->GetIConsole()->ExecuteString(c.c_str());
      }
      start = end + 1;
    }
  }
  if (s.quitAfter && frame >= s.quitAfter && system)
  {
    if (system->GetILog())
      system->GetILog()->Log("%s: FC_QUIT_AFTER_FRAMES reached (%d)", rendererName, frame);
    s.quitAfter = 0;
    system->Quit();
  }
}

bool FcWritePNG(const char *path, const unsigned char *px, int w, int h, int pitch, bool swapRB)
{
  if (!px || w <= 0 || h <= 0)
    return false;
  std::vector<unsigned char> raw((size_t)(w * 3 + 1) * h);
  for (int y = 0; y < h; y++)
  {
    unsigned char *row = &raw[(size_t)(w * 3 + 1) * y];
    row[0] = 0;
    const unsigned char *s = px + (size_t)pitch * y;
    for (int x = 0; x < w; x++)
    {
      row[1 + x * 3 + 0] = swapRB ? s[x * 4 + 2] : s[x * 4 + 0];
      row[1 + x * 3 + 1] = s[x * 4 + 1];
      row[1 + x * 3 + 2] = swapRB ? s[x * 4 + 0] : s[x * 4 + 2];
    }
  }
  uLongf zsize = compressBound((uLong)raw.size());
  std::vector<unsigned char> z(zsize);
  if (compress2(z.data(), &zsize, raw.data(), (uLong)raw.size(), 6) != Z_OK)
    return false;
  z.resize(zsize);
  FILE *f = fopen(path, "wb");
  if (!f)
    return false;
  static const unsigned char sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
  fwrite(sig, 1, 8, f);
  std::vector<unsigned char> ihdr;
  PutU32(ihdr, (uint32_t)w);
  PutU32(ihdr, (uint32_t)h);
  const unsigned char rest[5] = {8, 2, 0, 0, 0};   // 8-bit RGB
  ihdr.insert(ihdr.end(), rest, rest + 5);
  PutChunk(f, "IHDR", ihdr);
  PutChunk(f, "IDAT", z);
  PutChunk(f, "IEND", std::vector<unsigned char>());
  fclose(f);
  return true;
}
