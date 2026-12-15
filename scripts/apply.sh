#!/bin/sh
# Applies this repository's patches to your own copy of the Far Cry 1 source
# tree, in place. Safe to run again: it works out how many of the patches the
# tree already has (for example from an earlier version of this repository)
# and applies only the rest.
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

set -- "$here"/patches/*.patch
total=$#
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# Every file any patch touches.
for p in "$@"; do
  sed -n 's|^diff --git a/\(.*\) b/.*$|\1|p' "$p"
done | sort -u > "$tmp/files"

# Copies those files from the tree into a scratch folder.
snapshot() {
  rm -rf "$tmp/t"
  mkdir -p "$tmp/t"
  while IFS= read -r f; do
    if [ -e "$src/$f" ]; then
      mkdir -p "$tmp/t/$(dirname "$f")"
      cp "$src/$f" "$tmp/t/$f"
    fi
  done < "$tmp/files"
}

# patch_n N: path of the Nth patch.
patch_n() {
  i=0
  for p in "$here"/patches/*.patch; do
    i=$((i + 1))
    [ "$i" -eq "$1" ] && { echo "$p"; return; }
  done
}

# The tree has patches 1..k applied if undoing k, k-1, ..., 1 in that order
# succeeds. Try the largest k first.
applied=-1
k=$total
while [ "$k" -ge 1 ]; do
  snapshot
  ok=1
  i=$k
  while [ "$i" -ge 1 ]; do
    if ! (cd "$tmp/t" && git apply --reverse --whitespace=nowarn "$(patch_n "$i")" 2>/dev/null); then
      ok=0
      break
    fi
    i=$((i - 1))
  done
  if [ "$ok" -eq 1 ]; then
    applied=$k
    break
  fi
  k=$((k - 1))
done
if [ "$applied" -lt 0 ]; then
  if (cd "$src" && git apply --check "$(patch_n 1)" 2>/dev/null); then
    applied=0
  else
    echo "error: the patches do not match $src." >&2
    echo "The tree differs from the source they were made against, or was changed after patching." >&2
    echo "Details: (cd \"$src\" && git apply --check \"$(patch_n 1)\")" >&2
    exit 1
  fi
fi

i=1
for p in "$@"; do
  name=$(basename "$p")
  if [ "$i" -le "$applied" ]; then
    echo "$name: already applied"
  elif (cd "$src" && git apply --check "$p" 2>/dev/null); then
    (cd "$src" && git apply --whitespace=nowarn "$p")
    echo "$name: applied"
  else
    echo "error: $name does not apply to $src." >&2
    echo "The tree was changed after the earlier patches were applied." >&2
    echo "Details: (cd \"$src\" && git apply --check \"$p\")" >&2
    exit 1
  fi
  i=$((i + 1))
done

echo
echo "Done. Build with:"
echo "  cmake -S \"$here/LinuxPort\" -B build -DCMAKE_BUILD_TYPE=Release -DFARCRY_SOURCE_ROOT=\"$src\""
echo "  cmake --build build --parallel 6"
