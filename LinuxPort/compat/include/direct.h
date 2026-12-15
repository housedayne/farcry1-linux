/* Far Cry Linux port: stand-in for MSVC's <direct.h> (_mkdir, _getcwd, _chdir
   come from CryCommon/WinBase.h). Searched after the system headers. */
#ifndef FARCRY_COMPAT_DIRECT_H
#define FARCRY_COMPAT_DIRECT_H
#include <unistd.h>
#include <sys/stat.h>
#endif
