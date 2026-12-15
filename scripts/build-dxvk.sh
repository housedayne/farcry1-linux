#!/bin/sh
# Builds DXVK Native's Direct3D 9 library (D3D9 on Vulkan) for the Far Cry
# Linux port and installs it under <prefix> (default: ./deps/dxvk).
#
# Needs: git, meson, ninja, glslang (glslangValidator), a C++17 compiler,
# SDL2 development files. On Arch/CachyOS:
#   sudo pacman -S --needed git meson ninja glslang sdl2-compat
#
# Usage: scripts/build-dxvk.sh [prefix]
# Then configure the port with -DFARCRY_DXVK_PREFIX=<prefix>.
set -eu
DXVK_TAG=v3.2.1
prefix=$(realpath -m "${1:-deps/dxvk}")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

git clone --depth 1 --branch "$DXVK_TAG" --recurse-submodules --shallow-submodules \
  https://github.com/doitsujin/dxvk.git "$work/dxvk"
meson setup "$work/build" "$work/dxvk" \
  --buildtype=release --prefix="$prefix" --libdir=lib \
  -Denable_d3d8=false -Denable_d3d10=false -Denable_d3d11=false -Denable_dxgi=false \
  -Dnative_sdl2=enabled -Dnative_sdl3=disabled -Dnative_glfw=disabled
# A bounded job count: an unbounded parallel build can run a desktop out of memory.
ninja -C "$work/build" -j "$(( $(nproc) > 6 ? 6 : $(nproc) ))"
ninja -C "$work/build" install
echo
echo "DXVK $DXVK_TAG installed in $prefix"
echo "Configure the port with: -DFARCRY_DXVK_PREFIX=$prefix"
