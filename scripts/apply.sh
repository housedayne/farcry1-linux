#!/bin/sh
# Applies this repository's patches to your own copy of the Far Cry 1 source
# tree, in place. Safe to run twice: an already-patched tree is detected.
#
# usage: scripts/apply.sh /path/to/Far-Cry-1-Source-Full
#
# Needs git (only "git apply" is used; the source tree does not have to be a
# git repository).
set -eu

src=${1:?usage: scripts/apply.sh /path/to/Far-Cry-1-Source-Full}
here=$(cd "$(dirname "$0")/.." && pwd)

if [ ! -f "$src/CryCommon/platform.h" ] || [ ! -f "$src/CrySystem/CryPak.cpp" ]; then
  echo "error: $src does not look like the Far Cry 1 source tree (no CryCommon/platform.h)" >&2
  exit 1
fi
command -v git >/dev/null || { echo "error: git is required" >&2; exit 1; }

cd "$src"
for p in "$here"/patches/*.patch; do
  name=$(basename "$p")
  if git apply --reverse --check "$p" 2>/dev/null; then
    echo "$name: already applied"
  elif git apply --check "$p" 2>/dev/null; then
    git apply --whitespace=nowarn "$p"
    echo "$name: applied"
  else
    echo "error: $name does not apply to $src." >&2
    echo "The tree differs from the source this patch was made against, or was partly patched." >&2
    echo "Details: (cd \"$src\" && git apply --check \"$p\")" >&2
    exit 1
  fi
done

echo
echo "Done. Build with:"
echo "  cmake -S \"$here/LinuxPort\" -B build -DCMAKE_BUILD_TYPE=Release -DFARCRY_SOURCE_ROOT=\"$src\""
echo "  cmake --build build --parallel"
