#!/bin/bash
# Fills the ogles2-texfirst package directory ($1): tests/perf/texfirst.c
# against this tree's libogles3.a, with its library and compiler. Called by
# ../build_package.sh.
set -eu
PKG=$1
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
B=${B:-$HOME/ogles2-build/m68k}
V=${V:-$HOME/ogles2-build/v3dglslc}
TC=${TC:-$HOME/amiga-gcc-install}
make -C "$REPO" -j8 B="$B" "$B/ogles3.library" "$B/libogles3.a" > /dev/null
mkdir -p "$PKG/libs" "$PKG/bin"
"$TC/bin/m68k-amigaos-gcc" -std=gnu99 -O2 -mcpu=68020 -m68881 -mcrt=clib2 -fno-builtin -Wall -I"$REPO/include" \
    -I"$B/gen/include" "$REPO/tests/perf/texfirst.c" -L"$B" -logles3 -o "$PKG/bin/texfirst"
cp "$B/ogles3.library" "$PKG/libs/"
cp "$V/v3dglslc.stripped" "$PKG/libs/v3dglslc3"
