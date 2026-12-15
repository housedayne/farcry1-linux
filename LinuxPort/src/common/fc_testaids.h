// Linux port: test aids shared by the renderers (driven by environment
// variables, for automated and remote testing):
//   FC_SCREENSHOT_FRAMES=60,300   capture these presented frames as PNG
//   FC_SCREENSHOT_DIR=dir         where those captures go (default: cwd)
//   FC_EXEC="300:cmd a;cmd b|900:cmd c"  run console commands after those frames
//   FC_QUIT_AFTER_FRAMES=900      quit after that many frames
#pragma once
#include <string>

struct ISystem;

namespace FcTestAids
{
  // Path for a capture of this presented frame (1-based), or "" if none is due.
  std::string ShotPath(int frame);
  // After frame `frame` (1-based) was presented: runs FC_EXEC, handles quitting.
  void AfterPresent(int frame, ISystem *system, const char *rendererName);
}

// Writes a w x h 32-bit image (rows `pitch` bytes apart) as an RGB PNG.
// swapRB: the source is BGRA.
bool FcWritePNG(const char *path, const unsigned char *px, int w, int h, int pitch, bool swapRB);
