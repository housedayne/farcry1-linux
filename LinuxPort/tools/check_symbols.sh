#!/bin/sh
# Lists, for each engine module in a build's bin/ folder, the symbols it needs
# that neither the system libraries it links nor any other module provide.
# Engine modules are loaded with dlopen at run time, so a missing symbol shows
# up only when the module is loaded; this finds them after a build.
#
# usage: LinuxPort/tools/check_symbols.sh <build>/bin
set -eu
bin=${1:?usage: check_symbols.sh <build>/bin}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# Everything defined by our modules and the Win32 emulation library.
for f in "$bin"/*.so "$bin"/farcry_server; do
  [ -e "$f" ] || continue
  nm -D --defined-only "$f" 2>/dev/null | awk '{print $NF}'
done | sort -u > "$tmp/defined"

status=0
for f in "$bin"/*.so "$bin"/farcry_server; do
  [ -e "$f" ] || continue
  # Undefined, excluding versioned system symbols (glibc, libstdc++, libgcc)
  # and weak references.
  nm -D --undefined-only "$f" | awk '$1 == "U" {print $2}' | grep -v '@' | sort -u > "$tmp/undef"
  comm -23 "$tmp/undef" "$tmp/defined" > "$tmp/missing"
  n=$(wc -l < "$tmp/missing")
  if [ "$n" -gt 0 ]; then
    status=1
    echo "$(basename "$f"): $n unresolved"
    c++filt < "$tmp/missing" | sed 's/^/    /'
  else
    echo "$(basename "$f"): ok"
  fi
done
exit $status
