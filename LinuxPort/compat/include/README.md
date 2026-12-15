Stand-ins for MSVC-only headers that engine files include unconditionally
(`<io.h>`, `<direct.h>`). The build adds this folder with `-idirafter`, so the
compiler looks here only when a header is not found anywhere else. Keep these
files minimal: declarations belong in `CryCommon/WinBase.h`.
