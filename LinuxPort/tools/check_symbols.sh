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

# Everything defined by our modules and the Win32 emulation library. Only one
# renderer is loaded at a time, so renderers do not count as providers for
# each other: each is checked against the non-renderer modules only.
for f in "$bin"/*.so "$bin"/farcry_server; do
  [ -e "$f" ] || continue
  case "$(basename "$f")" in xrender*) continue ;; esac
  nm -D --defined-only "$f" 2>/dev/null | awk '{print $NF}'
done | sort -u > "$tmp/defined"

status=0
for f in "$bin"/*.so "$bin"/farcry_server; do
  [ -e "$f" ] || continue
  # Undefined, excluding versioned system symbols (glibc, libstdc++, libgcc)
  # and weak references.
  nm -D --undefined-only "$f" | awk '$1 == "U" {print $2}' | grep -v '@' | sort -u > "$tmp/undef"
  # Plus what the module's own linked libraries (SDL2, Vulkan, zlib...) define.
  cp "$tmp/defined" "$tmp/have"
  # Renderers are checked alone; other modules may use what the default
  # renderer (always one of them is loaded) provides.
  case "$(basename "$f")" in
    xrender*) nm -D --defined-only "$f" 2>/dev/null | awk '{print $NF}' >> "$tmp/have" ;;
    *) [ -e "$bin/xrenderd3d9.so" ] && nm -D --defined-only "$bin/xrenderd3d9.so" 2>/dev/null | awk '{print $NF}' >> "$tmp/have" ;;
  esac
  LD_LIBRARY_PATH="$bin${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" ldd "$f" 2>/dev/null |
    awk '$2 == "=>" && $3 ~ /^\// {print $3}' | while read -r lib; do
      nm -D --defined-only "$lib" 2>/dev/null | awk '{print $NF}' | sed 's/@.*//'
    done >> "$tmp/have"
  sort -u -o "$tmp/have" "$tmp/have"
  comm -23 "$tmp/undef" "$tmp/have" > "$tmp/missing"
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
