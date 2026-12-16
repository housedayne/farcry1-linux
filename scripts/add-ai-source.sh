#!/bin/sh
# Adds the complete CryAISystem source to a Far Cry source tree.
#
# The source release is missing 29 of CryAISystem's 50 files, including the
# AI's core (CAISystem, AIObject, GoalOp, GoalPipe, Puppet, ...). Without
# them the port builds a stand-in AI and single-player has no enemies. If you
# have a copy of the complete module (a CryAISystem folder, or a .zip of
# one), this copies the missing files into your source tree - it never
# replaces files that are already there - and applies the port's Linux fixes
# to them (patches/ai/). Then configure and build as usual: CMake builds the
# real AI when CryAISystem/CAISystem.cpp exists.
#
# Usage: scripts/add-ai-source.sh <CryAISystem folder or .zip> <Far Cry source root>
# Needs git (only "git apply") and, for a .zip, unzip or python3.
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
patch="$here/patches/ai/0001-ai-linux.patch"
[ $# -eq 2 ] || { echo "usage: $0 <CryAISystem folder or .zip> <Far Cry source root>" >&2; exit 2; }
from=$1
src=$(cd "$2" && pwd)
dest="$src/CryAISystem"
[ -d "$dest" ] || { echo "$dest not found: is $2 the Far Cry source root?" >&2; exit 1; }

tmp=""
cleanup() { [ -n "$tmp" ] && rm -rf "$tmp"; }
trap cleanup EXIT
if [ -f "$from" ]; then
  tmp=$(mktemp -d)
  if command -v unzip >/dev/null 2>&1; then
    unzip -q "$from" -d "$tmp"
  else
    python3 -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' "$from" "$tmp"
  fi
  from=$tmp
fi
# The folder that holds CAISystem.cpp (any depth).
core=$(find "$from" -iname CAISystem.cpp | head -n 1)
[ -n "$core" ] || { echo "No CAISystem.cpp in $1: this is not the complete CryAISystem." >&2; exit 1; }
aidir=$(dirname "$core")

if [ -e "$dest/CAISystem.cpp" ]; then
  if (cd "$src" && git apply --reverse --check "$patch" 2>/dev/null); then
    echo "The complete AI source is already in place, with the Linux fixes."
    exit 0
  fi
fi

added=0
for f in "$aidir"/*; do
  [ -f "$f" ] || continue
  name=$(basename "$f")
  # Skip files the tree already has, whatever their case.
  if ls "$dest" | grep -qixF "$name"; then continue; fi
  cp "$f" "$dest/$name"
  added=$((added + 1))
done
echo "Added $added files to $dest."

if (cd "$src" && git apply --check "$patch" 2>/dev/null); then
  (cd "$src" && git apply --whitespace=nowarn "$patch")
  echo "Applied the Linux fixes (patches/ai/0001-ai-linux.patch)."
else
  echo "The Linux fixes do not apply to these files; they may be a different version of the module." >&2
  echo "Details: (cd \"$src\" && git apply --check \"$patch\")" >&2
  exit 1
fi
echo
echo "Now configure and build again; CMake reports \"building the real AI\":"
echo "  cmake -S LinuxPort -B build && cmake --build build --parallel 6"
