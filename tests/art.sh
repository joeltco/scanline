#!/bin/bash
# Explicit integration test, four images, up to three attempts on missing slots on a new isolated fixture only.
set -eu
root=$(pwd)
work=$(mktemp -d)
echo "$work"
make -C deps/bearssl-0.6 -j2 lib >/dev/null
cc -O2 -Wall -Werror -Itests/net -Ideps/bearssl-0.6/inc tests/art.c source/{art,thumbs,launch,github}.c deps/bearssl-0.6/build/libbearssl.a -lpng -o "$work/art"
cd "$work"
unzip -q "$root/dist/Scanline-2.3.4-SD.zip" -d sd:
echo fixture >'sd:/fceugx/roms/NES/Super Mario Bros. (World).nes'
echo fixture >'sd:/fceugx/roms/NES/unknown_private.nes'
echo fixture >sd:/roms/arcade/classic/galaga.zip
echo fixture >sd:/roms/arcade/TATE/classic/galaga.zip
ulimit -c 0
timeout 120 ./art
