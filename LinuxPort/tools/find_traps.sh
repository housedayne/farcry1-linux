#!/bin/sh
# Lists functions in the built modules that contain a compiler-inserted trap
# (ud2). With -fpermissive, MSVC-isms such as a missing return type or a
# missing return statement compile silently and become a trap that kills the
# game with "Illegal instruction" when reached. Each hit is worth a look;
# some are harmless (code after a return that the compiler marks unreachable).
# Usage: find_traps.sh <build>/bin
bin=${1:?usage: find_traps.sh <build>/bin}
for f in "$bin"/*.so "$bin"/farcry "$bin"/farcry_server; do
  [ -e "$f" ] || continue
  objdump -d --no-show-raw-insn -C "$f" 2>/dev/null |
    awk -v F="$(basename "$f")" '/^[0-9a-f]+ <.*>:$/ {fn=$0} /\tud2/ {print F": "fn}'
done | sort -u
