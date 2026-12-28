#!/bin/bash
# Fills the ogles2-m9-1 package directory ($1): where the binner keeps its
# tile state (ogles2's GitHub issue 7), m9_tilestate, from ogles2pi3. Called
# by ../build_package.sh. LIB=<a library>: that one instead of the one built
# here.
set -eu
PKG=$1
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
B=${B:-$HOME/ogles2-build/m68k}
make -C "$REPO" -j8 B="$B" "$B/ogles3.library" "$B/tests/m9_tilestate" > /dev/null
make -C "$REPO" B="$B" test-v3dp > /dev/null
mkdir -p "$PKG/bin/libs" "$PKG/libs"
cp "${LIB:-$B/ogles3.library}" "$PKG/libs/ogles3.library"
cp "${LIB:-$B/ogles3.library}" "$PKG/bin/libs/ogles3.library" # the test loads it, whatever is installed
cp "$B/tests/m9_tilestate" "$PKG/bin/"
cp "$B"/v3dp/*.v3dp "$PKG/bin/"
