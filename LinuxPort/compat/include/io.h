/* Far Cry Linux port: stand-in for MSVC's <io.h>. Searched only after the
   system headers (-idirafter), so it never hides a real header. The _find*,
   _access etc. functions themselves come from CryCommon/WinBase.h. */
#ifndef FARCRY_COMPAT_IO_H
#define FARCRY_COMPAT_IO_H
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#endif
