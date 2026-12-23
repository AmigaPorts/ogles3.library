#!/bin/bash
# funcsizes.sh [FILE...]: which functions of ogles3/FILE.c (draw) GCC compiles
# to other code than in HEAD: their instructions there and here ("-": none; the
# same number: other instructions). A line in the draw path can move GCC's
# inlining: glDrawElements becomes a stub, one more call a draw. From GCC's
# assembler text: the objects' symbols (hunk format) have no sizes, and some
# local ones a wrong address (docs/GLES3_PLAN.md, 2026-12-23).
# Run in WSL from the repository, after a build: it needs $B (local.env).
cd "$(dirname "$0")/../.." || exit 1; [ -f local.env ] && . ./local.env > /dev/null
B=${B:-$HOME/ogles3-build/m68k}; T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
git archive HEAD Makefile ogles3 v3dcore include v3dp | tar x -C "$T"
for f in "${@:-draw}"; do
    cmd=$(make -n -B B="$B" "$B/obj/ogles3/$f.o" 2> /dev/null | grep -- " -c ogles3/$f.c " | sed "s# -c # -S #; s# -o .*##")
    [ -n "$cmd" ] || { echo "$f: no compile command"; continue; }
    (cd "$T" && eval "$cmd -o $T/head.s") & eval "$cmd -o $T/now.s"; wait
    echo "== $f.c: HEAD, now"
    python3 - "$T/head.s" "$T/now.s" <<'P'
import re, sys
def funcs(p):
    r, name = {}, None
    for l in open(p, errors='replace'):
        m = re.match(r'(_[A-Za-z]\w*(?:\.\w+)*):', l)
        if m: name = re.sub(r'\.\d+(?=\.|$)', '', m[1])
        elif name and re.match(r'\s+[a-z]', l) and not re.match(r'\s+\.', l):
            r.setdefault(name, []).append(re.sub(r'\.?L\w*\d+|\.\d+\b', 'L', l.strip()))
    return r
a, b = funcs(sys.argv[1]), funcs(sys.argv[2])
for n in sorted(set(a) | set(b)):
    if a.get(n) != b.get(n): print('  %-44s %6s %6s' % (n, *(len(x[n]) if n in x else '-' for x in (a, b))))
print('  %d functions, %d as in HEAD' % (len(b), sum(a.get(n) == b[n] for n in b)))
P
done
