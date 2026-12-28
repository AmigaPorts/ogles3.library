#!/bin/bash
# Fills the ogles2-m6-5 package directory ($1): Quake III Arena with
# ioquake3's renderergl2 on ogles3.library directly (no gl4es), the released
# build 299 (ports/ioq3/sources.sh, ioq3_game: the game, its modules and its
# compiled shaders for 640x480 and 1920x1080, as packed for users), with this
# copy's library and on-target shader compiler. Other modes or settings
# compile their shaders at their first start, into cache/. The game data
# stays where it is installed on the A1200 (Run-M1's Q3DATA).
# Called by ../build_package.sh.
set -eu
PKG=$1
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
B=${B:-$HOME/ogles2-build/m68k}
BS=${BS:-$HOME/ogles2-build/m68k-sync}
V=${V:-$HOME/ogles2-build/v3dglslc}
G=$B/ioq3game

make -C "$REPO" -j8 B="$BS" EXTRA_CFLAGS=-DOGLES3_LOG_SYNC > /dev/null
. "$REPO/ports/ioq3/sources.sh" --functions-only
ioq3_game "$G" || exit 1
mkdir -p "$PKG/libs" "$PKG/bin/shaders" "$PKG/home/baseq3" "$PKG/cache"
cp "$BS/ogles3.library" "$PKG/libs/"
cp "$V/v3dglslc.stripped" "$PKG/libs/v3dglslc3"
cp "$G/Quake3-GLES3/quake3-gl2" "$G"/Quake3-GLES3/baseq3/*.dll "$BS/cmd/OGLES3Log" "$PKG/bin/"
cp "$G"/Quake3-GLES3/shaders/* "$PKG/bin/shaders/"
cp "$G"/Quake3-GLES3/baseq3/*.dll "$PKG/home/baseq3/"
