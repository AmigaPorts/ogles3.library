#!/bin/bash
# Builds the release: ~/ogles3-build/release/ogles3/ (the tree) and the
# archives ogles3-<version>.lha (users), ogles3-<version>-sdk.lha (with the
# SDK), ogles3-<version>-sdk.zip (the SDK alone) and ogles3-<version>-demos.zip
# (the ES 3 demos, ready to run). Run inside WSL:
#   bash release/build_release.sh        (into ~/ogles3-build/release)
#   bash release/build_release.sh dist   (and copies them to release/dist/)
#   bash release/build_release.sh sdl    (also the SDL archive; with dist too)
# The SDL archive, ogles3-<version>-sdl.lha and -sdl.zip, holds SDL2 and SDL3
# with the ogles3 backend (ports/sdl2, ports/sdl3, built here), PiStorm3D's
# MiniGL SDK (SDL links it for its desktop-GL path) and two examples built
# from the SDK as assembled; it unpacks over the SDK archive.
#
# It builds the library, the import libraries (GCC and vbcc) and OGLES3Log,
# compiles the examples' shaders with the offline compiler (host v3dglslc)
# and the examples themselves with the SDK's own Makefile, from the SDK as
# assembled, so the SDK is what is tested. The on-target compiler
# (v3dglslc.stripped) must be the build of the same Mesa as the host one:
# tools/v3dglslc/test/compare_v3dp.sh checks that.
set -eu
REPO=$(cd "$(dirname "$0")/.." && pwd)
HERE=$REPO/release
B=${B:-$HOME/ogles3-build/m68k}
V=${V:-$HOME/ogles3-build/v3dglslc}
TC=${TC:-$HOME/amiga-gcc-install}
VBCC=${VBCC:-$HOME/vbcc}
MESA=${MESA:-$HOME/mesa-build-gles3/mesa}
LHA=${LHA:-$HOME/tools/bin/lha}
OUT=${OUT:-$HOME/ogles3-build/release}
PISTORM3D_SDK=${PISTORM3D_SDK:-/mnt/c/- CPP/pistorm3d/SDK}
DIST=0
SDL=0
for a in "$@"; do
    case $a in
    dist) DIST=1 ;;
    sdl) SDL=1 ;;
    *) echo "usage: build_release.sh [dist] [sdl]"; exit 1 ;;
    esac
done

VER=$(sed -n 's/^#define OGLES3_LIB_VERSION *\([0-9]*\).*/\1/p' "$REPO/ogles3/ogles3_internal.h")
REV=$(sed -n 's/^#define OGLES3_LIB_REVISION *\([0-9]*\).*/\1/p' "$REPO/ogles3/ogles3_internal.h")
VERSION=$VER.$REV
CREV=$(sed -n 's/^#define OGLES3_COMPILER_REVISION *\([0-9]*\).*/\1/p' "$REPO/ogles3/ogles3_internal.h")
# the archives' name: the release (OGLES3_RELEASE), which may be newer than the library's version.revision
RELEASE=$(sed -n 's/^#define OGLES3_RELEASE *"\([^"]*\)".*/\1/p' "$REPO/ogles3/ogles3_internal.h")
RELEASE=${RELEASE:-$VERSION}
R=$OUT/ogles3
echo "ogles3 $RELEASE (library $VERSION) -> $R"

# ---- builds
make -C "$REPO" -j8 B="$B" > /dev/null
make -C "$REPO" B="$B" vbcc > /dev/null
[ -f "$V/v3dglslc.stripped" ] && [ -x "$V/host/v3dglslc" ] || {
    echo "needs $V/v3dglslc.stripped and $V/host/v3dglslc (tools/v3dglslc/build_m68k.sh, build_host.sh)"
    exit 1
}
# The compiler's $VER has its own revision (build_m68k.sh), which
# Install-ogles3 compares the installed compiler with.
LC_ALL=C grep -aq "\$VER: v3dglslc3 $VER.$CREV " "$V/v3dglslc.stripped" ||
    { echo "$V/v3dglslc.stripped is not v3dglslc3 $VER.$CREV: build_m68k.sh again"; exit 1; }
[ "$(grep -c "Version >NIL: LIBS:" "$HERE/Install-ogles3")" = \
  "$(grep -cE "Version >NIL: LIBS:(ogles3.library $VER $REV|v3dglslc3 $VER $CREV) FILE" "$HERE/Install-ogles3")" ] ||
    { echo "Install-ogles3 compares LIBS: with another version than $VER $REV (v3dglslc3: $VER $CREV)"; exit 1; }

rm -rf "$R" "$OUT/ogles3-$RELEASE.lha" "$OUT/work"
mkdir -p "$R"/{Libs,C,Examples,SDK/include,SDK/lib,SDK/doc,SDK/examples,licences/Mesa} "$OUT/work"

# Text files: LF line ends and ASCII, as AmigaOS's tools expect.
text() { # source destination
    sed 's/\r$//' "$1" > "$2"
    if LC_ALL=C grep -nP '[^\x00-\x7F]' "$2"; then echo "non-ASCII in $1"; exit 1; fi
}

# ---- the user's part
text "$HERE/ReadMe" "$R/ReadMe"
text "$HERE/Install-ogles3" "$R/Install-ogles3"
cp "$B/ogles3.library" "$R/Libs/"
cp "$V/v3dglslc.stripped" "$R/Libs/v3dglslc3"
cp "$B/cmd/OGLES3Log" "$R/C/"
$TC/bin/m68k-amigaos-strip "$R/C/OGLES3Log"

# ---- licences (LICENSE and the Khronos/third-party notices may hold UTF-8)
sed 's/\r$//' "$REPO/LICENSE" > "$R/LICENSE"
for f in "$REPO"/licences/*; do sed 's/\r$//' "$f" > "$R/licences/$(basename "$f")"; done
cp "$MESA/docs/license.rst" "$R/licences/Mesa/license.txt"
for l in MIT Apache-2.0 BSL-1.0; do cp "$MESA/licenses/$l" "$R/licences/Mesa/$l.txt"; done
cat > "$R/licences/Mesa/ReadMe" <<'EOF'
LIBS:v3dglslc3 is Mesa's GLSL compiler and V3D back end (Mesa 74b6971 with the
patches in the ogles3 source, tools/v3dglslc/patches). The Mesa files it is
built from are MIT (MIT.txt; license.txt is Mesa's own summary); header-only
parts of Mesa's util library carry Apache-2.0 or BSL-1.0 alternatives, whose
texts are here too.
EOF

# ---- SDK: headers (the repository's and the generated ones), import libraries
mkdir -p "$R/SDK/sfd"
cp "$REPO/sfd/ogles3_lib.sfd" "$R/SDK/sfd/"
cp -r "$REPO/include/." "$R/SDK/include/"
cp -r "$B/gen/include/." "$R/SDK/include/"
find "$R/SDK/include" -type f -name '*.h' -exec sed -i 's/\r$//' {} +
cp "$B/libogles3.a" "$R/SDK/lib/"
cp "$B/vbcc/ogles3.lib" "$R/SDK/lib/"
# Autodoc: a form feed before each entry
sed 's/\r$//' "$HERE/ogles3.doc" | awk 'NR > 1 && /^ogles3\.library\/[^ ]+ +ogles3\.library\// {printf "\f"} {print}' \
    > "$R/SDK/doc/ogles3.doc"
text "$HERE/GettingStarted.txt" "$R/SDK/doc/GettingStarted.txt"
for f in Makefile triangle.c triangle_shaders.h cube.c cube_shaders.h boingocean.c boingocean_shaders.h; do
    text "$HERE/examples/$f" "$R/SDK/examples/$f"
done
# Boing 2026: a project of its own (its shaders' sources in shaders/)
B26=$HERE/examples/boing2026
mkdir -p "$R/SDK/examples/boing2026/shaders" "$R/SDK/examples/boing2026/tools"
for f in Makefile ReadMe.txt boing2026.c boing2026_shaders.h tools/embed_shaders.py; do
    text "$B26/$f" "$R/SDK/examples/boing2026/$f"
done
for f in "$B26"/shaders/*; do text "$f" "$R/SDK/examples/boing2026/shaders/$(basename "$f")"; done
# Boing 2026 for OpenGL ES 3: the same, its GLSL ES 3.00 shaders beside
# Boing 2026's own (its ES 2.0 way)
B3=$HERE/examples/boing2026-ogles3
mkdir -p "$R/SDK/examples/boing2026-ogles3/shaders" "$R/SDK/examples/boing2026-ogles3/tools"
for f in Makefile ReadMe.txt boing2026-ogles3.c boing2026-ogles3_shaders.h tools/embed_shaders.py; do
    text "$B3/$f" "$R/SDK/examples/boing2026-ogles3/$f"
done
for f in "$B3"/shaders/*; do text "$f" "$R/SDK/examples/boing2026-ogles3/shaders/$(basename "$f")"; done
# Boing Ocean for OpenGL ES 3: the same (its ES 2.0 way is ../boingocean.c's
# shaders, from ../boingocean_shaders.h)
O3=$HERE/examples/boingocean-ogles3
mkdir -p "$R/SDK/examples/boingocean-ogles3/shaders" "$R/SDK/examples/boingocean-ogles3/tools"
for f in Makefile ReadMe.txt boingocean-ogles3.c boingocean-ogles3_shaders.h tools/embed_shaders.py; do
    text "$O3/$f" "$R/SDK/examples/boingocean-ogles3/$f"
done
for f in "$O3"/shaders/*; do text "$f" "$R/SDK/examples/boingocean-ogles3/shaders/$(basename "$f")"; done
# Boing Swarm for OpenGL ES 3.1: the same (its ES 2.0 way in its own shaders)
S3=$HERE/examples/boingswarm-ogles3
mkdir -p "$R/SDK/examples/boingswarm-ogles3/shaders" "$R/SDK/examples/boingswarm-ogles3/tools"
for f in Makefile ReadMe.txt boingswarm-ogles3.c boingswarm-ogles3_shaders.h tools/embed_shaders.py; do
    text "$S3/$f" "$R/SDK/examples/boingswarm-ogles3/$f"
done
for f in "$S3"/shaders/*; do text "$f" "$R/SDK/examples/boingswarm-ogles3/shaders/$(basename "$f")"; done
# Juggler RT for OpenGL ES 3.1: the same, with its scenes and its PC check
J3=$HERE/examples/juggler-ogles3
mkdir -p "$R/SDK/examples/juggler-ogles3/shaders" "$R/SDK/examples/juggler-ogles3/scenes"     "$R/SDK/examples/juggler-ogles3/tools"
for f in Makefile ReadMe.txt juggler-ogles3.c juggler_gl.h juggler_scene.h juggler-ogles3_shaders.h     tools/embed_shaders.py tools/pccheck.c tools/pccheck.sh; do
    text "$J3/$f" "$R/SDK/examples/juggler-ogles3/$f"
done
for f in "$J3"/shaders/*; do text "$f" "$R/SDK/examples/juggler-ogles3/shaders/$(basename "$f")"; done
for f in "$J3"/scenes/*; do text "$f" "$R/SDK/examples/juggler-ogles3/scenes/$(basename "$f")"; done

# ---- the examples' shader binaries: the GLSL byte for byte as the programs
# pass it, compiled by the offline compiler, named by hash
W=$OUT/work
gcc -O2 -o "$W/emit" "$HERE/emit_shaders.c"
mkdir -p "$W/src" "$W/v3dp"
(cd "$W/src" && ../emit)
for p in triangle cube boingocean blit height sky; do
    "$V/host/v3dglslc" -o "$W/v3dp" "$W/src/$p.vert" "$W/src/$p.frag" > "$W/v3dglslc-$p.txt" 2>&1 || {
        cat "$W/v3dglslc-$p.txt"; exit 1; }
done
python3 "$REPO/v3dp/v3dp_hashname.py" "$W"/v3dp/*.v3dp
mkdir -p "$R/Examples/shaders"
cp "$W"/v3dp/*.v3dp "$R/Examples/shaders/"
# Boing 2026's, from its shaders/ as shipped in the SDK (its header embeds the
# same bytes); its shadow map is a depth texture, so some come with a .v3dw.
rm -rf "$W/v3dp-b26" && mkdir -p "$W/v3dp-b26"
(cd "$R/SDK/examples/boing2026/shaders" && "$V/host/v3dglslc" -o "$W/v3dp-b26" \
    ball.vert ball.frag room.vert room.frag screen.vert blur.frag screen.vert composite.frag \
    shadow.vert shadow.frag flare.vert flare.frag > "$W/v3dglslc-b26.txt" 2>&1) || { cat "$W/v3dglslc-b26.txt"; exit 1; }
python3 "$REPO/v3dp/v3dp_hashname.py" "$W"/v3dp-b26/*
cp "$W"/v3dp-b26/* "$R/Examples/shaders/"
# Every shader's record (.v3ds) beside them: with v3dglslc installed, a
# shader without one starts the compiler at glCompileShader, binaries or
# not (1.3 shipped none: the examples started it after every boot).
python3 "$REPO/v3dp/v3ds_record.py" "$R/Examples/shaders" "$W"/src/*.vert "$W"/src/*.frag \
    "$R"/SDK/examples/boing2026/shaders/* > "$W/v3ds.txt"
# Boing 2026 for OpenGL ES 3's, binaries and records, by its own Makefile
# from its shaders/ as shipped (its ES 2.0 programs are Boing 2026's, the
# same files again).
make -C "$R/SDK/examples/boing2026-ogles3" shaders V3DGLSLC="$V/host/v3dglslc" OGLES3="$REPO" \
    BUILD="$W/v3dp-b3" > "$W/v3dglslc-b3.txt" 2>&1 || { cat "$W/v3dglslc-b3.txt"; exit 1; }
cp "$W"/v3dp-b3/* "$R/Examples/shaders/"
# and the draw-time variants it needs that the default ones lack (made by the
# library on the A1200, as Boing Swarm's below)
cp "$B3"/variants/*.v3dx "$R/Examples/shaders/"
make -C "$R/SDK/examples/boingocean-ogles3" shaders V3DGLSLC="$V/host/v3dglslc" OGLES3="$REPO" \
    BUILD="$W/v3dp-o3" > "$W/v3dglslc-o3.txt" 2>&1 || { cat "$W/v3dglslc-o3.txt"; exit 1; }
cp "$W"/v3dp-o3/* "$R/Examples/shaders/"
make -C "$R/SDK/examples/boingswarm-ogles3" shaders V3DGLSLC="$V/host/v3dglslc" OGLES3="$REPO" \
    BUILD="$W/v3dp-s3" > "$W/v3dglslc-s3.txt" 2>&1 || { cat "$W/v3dglslc-s3.txt"; exit 1; }
cp "$W"/v3dp-s3/* "$R/Examples/shaders/"
# and the draw-time variants its lights need that the default ones lack (the
# library made them on the A1200, a first run with an empty cache: shipped,
# a first start compiles nothing). Made again when its shaders change.
cp "$S3"/variants/*.v3dx "$R/Examples/shaders/"
make -C "$R/SDK/examples/juggler-ogles3" shaders V3DGLSLC="$V/host/v3dglslc" OGLES3="$REPO"     BUILD="$W/v3dp-j3" > "$W/v3dglslc-j3.txt" 2>&1 || { cat "$W/v3dglslc-j3.txt"; exit 1; }
cp "$W"/v3dp-j3/* "$R/Examples/shaders/"

# ---- the examples, built from the SDK as shipped (GCC; vbcc to check)
cp -r "$R/SDK/." "$W/sdk/"
make -C "$W/sdk/examples" CC="$TC/bin/m68k-amigaos-gcc" > "$W/examples-gcc.txt"
for p in triangle cube boingocean; do
    $TC/bin/m68k-amigaos-strip -o "$R/Examples/$p" "$W/sdk/examples/$p" && chmod 755 "$R/Examples/$p"
done
# Boing 2026: GCC only (its sound calls BeginIO through GCC's inline assembly)
make -C "$W/sdk/examples/boing2026" CC="$TC/bin/m68k-amigaos-gcc" boing2026 >> "$W/examples-gcc.txt"
$TC/bin/m68k-amigaos-strip -o "$R/Examples/boing2026" "$W/sdk/examples/boing2026/boing2026" && chmod 755 "$R/Examples/boing2026"
text "$B26/ReadMe.txt" "$R/Examples/boing2026.txt"
make -C "$W/sdk/examples/boing2026-ogles3" CC="$TC/bin/m68k-amigaos-gcc" >> "$W/examples-gcc.txt"
$TC/bin/m68k-amigaos-strip -o "$R/Examples/boing2026-ogles3" "$W/sdk/examples/boing2026-ogles3/boing2026-ogles3" &&
    chmod 755 "$R/Examples/boing2026-ogles3"
text "$B3/ReadMe.txt" "$R/Examples/boing2026-ogles3.txt"
make -C "$W/sdk/examples/boingocean-ogles3" CC="$TC/bin/m68k-amigaos-gcc" >> "$W/examples-gcc.txt"
$TC/bin/m68k-amigaos-strip -o "$R/Examples/boingocean-ogles3" "$W/sdk/examples/boingocean-ogles3/boingocean-ogles3" &&
    chmod 755 "$R/Examples/boingocean-ogles3"
text "$O3/ReadMe.txt" "$R/Examples/boingocean-ogles3.txt"
make -C "$W/sdk/examples/boingswarm-ogles3" CC="$TC/bin/m68k-amigaos-gcc" >> "$W/examples-gcc.txt"
$TC/bin/m68k-amigaos-strip -o "$R/Examples/boingswarm-ogles3" "$W/sdk/examples/boingswarm-ogles3/boingswarm-ogles3" &&
    chmod 755 "$R/Examples/boingswarm-ogles3"
text "$S3/ReadMe.txt" "$R/Examples/boingswarm-ogles3.txt"
make -C "$W/sdk/examples/juggler-ogles3" CC="$TC/bin/m68k-amigaos-gcc" >> "$W/examples-gcc.txt"
$TC/bin/m68k-amigaos-strip -o "$R/Examples/juggler-ogles3" "$W/sdk/examples/juggler-ogles3/juggler-ogles3" &&
    chmod 755 "$R/Examples/juggler-ogles3"
text "$J3/ReadMe.txt" "$R/Examples/juggler-ogles3.txt"
# Boing Fluid Storm: prebuilt, the program only (release/prebuilt/boingfluidstorm:
# its own licence, CC BY-NC-ND 4.0, LICENSE item 5): copied, not built. Its
# shaders go in with the others' (named by hash: they cannot collide).
BF=$HERE/prebuilt/boingfluidstorm
cp "$BF/BoingFluidStorm" "$R/Examples/BoingFluidStorm" && chmod 755 "$R/Examples/BoingFluidStorm"
cp "$BF"/shaders/* "$R/Examples/shaders/"
text "$BF/BoingFluidStorm.looks" "$R/Examples/BoingFluidStorm.looks"
text "$BF/ReadMe.txt" "$R/Examples/BoingFluidStorm.txt"
text "$BF/LICENSE.txt" "$R/Examples/BoingFluidStorm-LICENSE.txt"
# Workbench icons, drawn by make_icons.py (the programs', their texts', the drawer's)
python3 "$HERE/make_icons.py" examples "$R/Examples"
python3 "$HERE/make_icons.py" drawer "$R" Examples
mkdir -p "$W/sdk-vbcc" && cp -r "$R/SDK/." "$W/sdk-vbcc/"
PATH=$VBCC/bin:$PATH VBCC=$VBCC make -C "$W/sdk-vbcc/examples" vbcc \
    VC="$VBCC/bin/vc +aos68k" VCFLAGS="-c99 -cpu=68020 -fpu=68881 -O1 -I$TC/m68k-amigaos/ndk-include" \
    > "$W/examples-vbcc.txt"
echo "examples: GCC and vbcc builds ok"

# ---- the archives
#   ogles3-<v>.lha      for users: library, compiler, installer, examples
#   ogles3-<v>-sdk.lha  the same with SDK/
#   ogles3-<v>-sdk.zip  SDK/ alone (with the licences), for cross development on a PC
#   ogles3-<v>-demos.zip  the ES 3 demos, to unpack and run: ogles3-demos/ holds
#                       the library in libs/ and only the demos' own shaders
# LhA archives: lh5, which every Amiga LhA/LZX/UnArc version reads.
rm -f "$OUT"/ogles3-$RELEASE*.lha "$OUT"/ogles3-$RELEASE*.zip
(cd "$OUT" && $LHA -ao5q "ogles3-$RELEASE-sdk.lha" ogles3)
rm -rf "$W/user" && mkdir -p "$W/user" && cp -r "$R" "$W/user/" && rm -rf "$W/user/ogles3/SDK"
(cd "$W/user" && $LHA -ao5q "$OUT/ogles3-$RELEASE.lha" ogles3)
S=$W/zip/ogles3-sdk-$RELEASE
rm -rf "$W/zip" && mkdir -p "$S" && cp -r "$R/SDK/." "$S/" && cp -r "$R/LICENSE" "$R/licences" "$S/"
python3 - "$W/zip" "ogles3-sdk-$RELEASE" "$OUT/ogles3-$RELEASE-sdk.zip" <<'EOF'
import os, sys, zipfile
base, top, out = sys.argv[1:]
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for d, dirs, files in os.walk(os.path.join(base, top)):
        dirs.sort()
        for f in sorted(files):
            p = os.path.join(d, f)
            z.write(p, os.path.relpath(p, base))
EOF
# The demos zip: the programs and texts as in Examples, their shaders (the
# builds' above, the variants, Boing Fluid Storm's prebuilt ones),
# its own ReadMe, the drawer's icons laid out for it, and the drawer's own
# icon beside it.
D=$W/demos/ogles3-demos
rm -rf "$W/demos" && mkdir -p "$D/libs" "$D/licences" "$D/shaders"
text "$HERE/ReadMe-demos.txt" "$D/ReadMe.txt"
sed 's/\r$//' "$REPO/LICENSE" > "$D/LICENSE"
for f in License_MiniGL_Library.txt License_V3D_ThirdParty.txt; do
    sed 's/\r$//' "$REPO/licences/$f" > "$D/licences/$f"
done
cp "$B/ogles3.library" "$D/libs/"
for p in boing2026-ogles3 boingocean-ogles3 boingswarm-ogles3 juggler-ogles3 BoingFluidStorm; do
    cp -p "$R/Examples/$p" "$R/Examples/$p.txt" "$D/"
done
cp "$R/Examples/BoingFluidStorm-LICENSE.txt" "$R/Examples/BoingFluidStorm.looks" "$D/"
# (one cp each: a shader two demos share is in both, the same file by its name)
for s in "$W"/v3dp-b3 "$B3"/variants "$W"/v3dp-o3 "$W"/v3dp-s3 "$S3"/variants "$W"/v3dp-j3 "$BF"/shaders; do
    cp "$s"/* "$D/shaders/"
done
# Boing Ocean for OpenGL ES 3's ES 2.0 way (key E) draws with Boing Ocean's
# own programs: compiled above with triangle's and cube's, so again alone,
# with their records
rm -rf "$W/v3dp-o2" && mkdir -p "$W/v3dp-o2"
for p in boingocean blit height sky; do
    "$V/host/v3dglslc" -o "$W/v3dp-o2" "$W/src/$p.vert" "$W/src/$p.frag" > "$W/v3dglslc-o2-$p.txt" 2>&1 || {
        cat "$W/v3dglslc-o2-$p.txt"; exit 1; }
done
python3 "$REPO/v3dp/v3dp_hashname.py" "$W"/v3dp-o2/*.v3dp
cp "$W"/v3dp-o2/*.v3dp "$D/shaders/"
python3 "$REPO/v3dp/v3ds_record.py" "$D/shaders" "$W"/src/{boingocean,blit,height,sky}.{vert,frag} > "$W/v3ds-o2.txt"
python3 "$HERE/make_icons.py" demos "$D"
python3 "$HERE/make_icons.py" drawer "$W/demos" ogles3-demos
python3 - "$W/demos" "$OUT/ogles3-$RELEASE-demos.zip" <<'EOF'
import os, sys, zipfile
base, out = sys.argv[1:]
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    def add(p, name):  # the programs 755, the rest 644 (files from /mnt/c are all 777)
        zi = zipfile.ZipInfo.from_file(p, name)
        top = os.path.dirname(name) == "ogles3-demos"
        prog = top and "." not in os.path.basename(name) and os.path.basename(name) != "LICENSE"
        zi.external_attr = (0o100755 if prog else 0o100644) << 16
        zi.compress_type = zipfile.ZIP_DEFLATED
        with open(p, "rb") as f:
            z.writestr(zi, f.read(), compresslevel=9)
    add(os.path.join(base, "ogles3-demos.info"), "ogles3-demos.info")
    for d, dirs, files in os.walk(os.path.join(base, "ogles3-demos")):
        dirs.sort()
        for f in sorted(files):
            p = os.path.join(d, f)
            add(p, os.path.relpath(p, base))
EOF
(cd "$OUT" && $LHA -l "ogles3-$RELEASE.lha" | tail -3)
ls -l "$OUT"/ogles3-$RELEASE*.lha "$OUT"/ogles3-$RELEASE*.zip
(cd "$OUT" && sha256sum ogles3-$RELEASE*.lha ogles3-$RELEASE*.zip)

# ---- "sdl": the SDL archive (unpacks over the SDK archive: the drawers merge)
#   ogles3-<v>-sdl.lha  ogles3/SDK/{SDL2,SDL3,MiniGL,doc/SDL.md,examples-sdl},
#                       ogles3/Examples/SDL, ogles3/licences, ogles3/ReadMe-SDL
#   ogles3-<v>-sdl.zip  the SDK part alone, under ogles3-sdk-<v>/ as the SDK zip
if [ $SDL = 1 ]; then
    B="$B" PISTORM3D_SDK="$PISTORM3D_SDK" bash "$REPO/ports/sdl2/build.sh" > "$W/sdl2-build.txt" 2>&1 ||
        { tail -20 "$W/sdl2-build.txt"; exit 1; }
    B="$B" PISTORM3D_SDK="$PISTORM3D_SDK" bash "$REPO/ports/sdl3/build.sh" > "$W/sdl3-build.txt" 2>&1 ||
        { tail -20 "$W/sdl3-build.txt"; exit 1; }
    L2=${SDL68K_SRC:-$HOME/sdl2-msn}/libSDL2-amigaos3-main
    L3=${SDL3_68K_SRC:-$HOME/sdl3-msn}/SDL3
    RS=$OUT/sdl/ogles3
    rm -rf "$OUT/sdl"
    mkdir -p "$RS"/SDK/{SDL2/include/SDL2,SDL2/lib,SDL3/include/SDL3,SDL3/lib,MiniGL,doc,examples-sdl}         "$RS/Examples/SDL" "$RS/licences"
    text "$HERE/ReadMe-SDL" "$RS/ReadMe-SDL"
    # Headers: SDL's public ones (its build configuration for AmigaOS 3 among them).
    cp "$L2"/include/*.h "$RS/SDK/SDL2/include/SDL2/"
    cp "$L3"/include/SDL3/*.h "$RS/SDK/SDL3/include/SDL3/"
    find "$RS/SDK/SDL2" "$RS/SDK/SDL3" -type f -name '*.h' -exec sed -i 's/\r$//' {} +
    cp "$B"/sdl2/libSDL2.a "$B"/sdl2/libSDL2_test.a "$RS/SDK/SDL2/lib/"
    cp "$B"/sdl3/libSDL3.a "$B"/sdl3/libSDL3_test.a "$RS/SDK/SDL3/lib/"
    # PiStorm3D's MiniGL SDK, its layout kept (its headers reach ../../../backend/).
    cp -r "$PISTORM3D_SDK/." "$RS/SDK/MiniGL/"
    text "$REPO/docs/SDL.md" "$RS/SDK/doc/SDL.md"
    for f in Makefile sdl2_sprites.c sdl3_gles2.c; do
        text "$HERE/examples-sdl/$f" "$RS/SDK/examples-sdl/$f"
    done
    sed 's/\r$//' "$L2/LICENSE" > "$RS/licences/SDL2-LICENSE.txt"
    sed 's/\r$//' "$L3/LICENSE.txt" > "$RS/licences/SDL3-LICENSE.txt"
    for f in License_MiniGL_Library.txt License_V3D_ThirdParty.txt; do
        sed 's/\r$//' "$REPO/licences/$f" > "$RS/licences/$f"
    done
    sed 's/\r$//' "$REPO/LICENSE" > "$RS/LICENSE"
    # The examples, built from the ogles3 SDK and this archive's SDK together.
    rm -rf "$W/sdk-sdl" && mkdir -p "$W/sdk-sdl" && cp -r "$R/SDK/." "$RS/SDK/." "$W/sdk-sdl/"
    make -C "$W/sdk-sdl/examples-sdl" CC="$TC/bin/m68k-amigaos-gcc" > "$W/examples-sdl.txt" 2>&1 ||
        { grep -v lang_reloc "$W/examples-sdl.txt" | tail -20; exit 1; } # the linker traces relocations on stderr
    for p in sdl2_sprites sdl3_gles2; do
        $TC/bin/m68k-amigaos-strip -o "$RS/Examples/SDL/$p" "$W/sdk-sdl/examples-sdl/$p" && chmod 755 "$RS/Examples/SDL/$p"
    done
    echo "SDL examples: built"
    rm -f "$OUT"/ogles3-$RELEASE-sdl.lha "$OUT"/ogles3-$RELEASE-sdl.zip
    (cd "$OUT/sdl" && $LHA -ao5q "$OUT/ogles3-$RELEASE-sdl.lha" ogles3)
    SZ=$W/zip-sdl/ogles3-sdk-$RELEASE
    rm -rf "$W/zip-sdl" && mkdir -p "$SZ" && cp -r "$RS/SDK/." "$SZ/" && cp -r "$RS/LICENSE" "$RS/licences" "$SZ/"
    text "$HERE/ReadMe-SDL" "$SZ/ReadMe-SDL"
    python3 - "$W/zip-sdl" "ogles3-sdk-$RELEASE" "$OUT/ogles3-$RELEASE-sdl.zip" <<'PYEOF'
import os, sys, zipfile
base, top, out = sys.argv[1:]
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for d, dirs, files in os.walk(os.path.join(base, top)):
        dirs.sort()
        for f in sorted(files):
            p = os.path.join(d, f)
            z.write(p, os.path.relpath(p, base))
PYEOF
    ls -l "$OUT"/ogles3-$RELEASE-sdl.lha "$OUT"/ogles3-$RELEASE-sdl.zip
fi

# ---- "dist": the archives into the repository (release/dist/), for those
# who develop on Windows without WSL's build output at hand. Only on request:
# each copy is a new 10 MB in the repository's history.
# What this run built replaces what is there; this release's SDL archives,
# when not built this time ("sdl" not given), are kept as they are.
if [ $DIST = 1 ]; then
    mkdir -p "$HERE/dist"
    for f in "$HERE"/dist/ogles3-*.lha "$HERE"/dist/ogles3-*.zip; do
        [ -e "$f" ] || continue
        case $(basename "$f") in
        ogles3-$RELEASE-sdl.*) [ $SDL = 0 ] || rm -f "$f" ;;
        *) rm -f "$f" ;;
        esac
    done
    for f in "$RELEASE.lha" "$RELEASE-sdk.lha" "$RELEASE-sdk.zip" "$RELEASE-demos.zip"; do
        cp "$OUT/ogles3-$f" "$HERE/dist/"
    done
    [ $SDL = 0 ] || cp "$OUT/ogles3-$RELEASE-sdl.lha" "$OUT/ogles3-$RELEASE-sdl.zip" "$HERE/dist/"
    (cd "$HERE/dist" && sha256sum ogles3-$RELEASE*.lha ogles3-$RELEASE*.zip > SHA256SUMS)
    echo "copied to $HERE/dist"
fi
