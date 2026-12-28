# The Quake III sources ports/ioq3 and ports/ioq3-gl2 build from; sourced by
# their build.sh. Each is a clone at a pinned commit in ~, made on first use:
#   IOQ3_SRC     the AmigaOS 3 engine: Cowcat's ioquake3 port with the
#                PiStorm changes and ogles3 (github.com/ladislawv/ioq3-amiga-ogles3, a fork of
#                github.com/RTyp3r/ioq3-amiga-ogles3)
#   IOQ3_UP_SRC  upstream ioquake3 (github.com/ioquake/ioq3), for
#                renderergl2 (ports/ioq3-gl2 only)
# Set either to a tree of your own (a working copy with changes, say) and it
# is used as it is: nothing is cloned or checked out there.

IOQ3_AMIGA_URL=${IOQ3_AMIGA_URL:-https://github.com/ladislawv/ioq3-amiga-ogles3.git}
IOQ3_AMIGA_COMMIT=5e6a9eabe31253cea74d7dfd33ec43d75bd26925 # its head of 2026-10-29 (build_ioq3_ogles3_wsl.sh)
IOQ3_UP_URL=${IOQ3_UP_URL:-https://github.com/ioquake/ioq3.git}
IOQ3_UP_COMMIT=83a776283bdb958f82db25554b5ed0966aaf6e49 # 2026-09-17

# clone_pinned DIR URL COMMIT: DIR at COMMIT, cloned or fetched as needed.
clone_pinned() {
    local dir=$1 url=$2 commit=$3
    # No password prompt: a build must not wait on one (a private repository
    # needs git credentials set up in WSL, see CONTRIBUTING.md).
    if [ ! -d "$dir/.git" ]; then
        GIT_TERMINAL_PROMPT=0 git clone -q "$url" "$dir" ||
            { echo "could not clone $url (a private repository needs git credentials in WSL)"; rm -rf "$dir"; return 1; }
    fi
    if ! git -C "$dir" cat-file -e "$commit^{commit}" 2>/dev/null; then
        GIT_TERMINAL_PROMPT=0 git -C "$dir" fetch -q origin || { echo "could not fetch $url"; return 1; }
    fi
    git -C "$dir" -c advice.detachedHead=false checkout -q "$commit" || { echo "$dir: no commit $commit"; return 1; }
}

# The released game, for tests/a1200/m6-5: build 299 as its repository has it
# packed (renderergl2 on ogles3.library, the game modules and the compiled
# shaders for 640x480 and 1920x1080). ioq3_game DIR: unpacked into DIR
# (DIR/Quake3-GLES3). Its commit is fetched into the engine's clone, whose
# checkout stays as it is.
IOQ3_GAME_URL=${IOQ3_GAME_URL:-https://github.com/ladislawv/ioq3-amiga.git}
IOQ3_GAME_COMMIT=a865e839fa982a57a7afa9498028216cc033a0f8 # tag build-299, 2026-12-07
IOQ3_GAME_LHA=Quake3-GLES3-299.lha
ioq3_game() {
    local dir=$1 src=$HOME/ioq3-amiga-ogles3 lha
    lha=$(command -v lha || echo "$HOME/tools/bin/lha")
    [ ! -f "$dir/$IOQ3_GAME_LHA.ok" ] || return 0
    [ -d "$src/.git" ] || clone_pinned "$src" "$IOQ3_AMIGA_URL" "$IOQ3_AMIGA_COMMIT" || return 1
    git -C "$src" cat-file -e "$IOQ3_GAME_COMMIT^{commit}" 2>/dev/null ||
        GIT_TERMINAL_PROMPT=0 git -C "$src" fetch -q "$IOQ3_GAME_URL" "$IOQ3_GAME_COMMIT" ||
        { echo "could not fetch $IOQ3_GAME_URL"; return 1; }
    rm -rf "$dir"
    mkdir -p "$dir"
    git -C "$src" show "$IOQ3_GAME_COMMIT:release/$IOQ3_GAME_LHA" > "$dir/$IOQ3_GAME_LHA" &&
        (cd "$dir" && "$lha" -xq "$IOQ3_GAME_LHA") && [ -f "$dir/Quake3-GLES3/quake3-gl2" ] ||
        { echo "could not unpack $IOQ3_GAME_LHA"; return 1; }
    touch "$dir/$IOQ3_GAME_LHA.ok"
}

# `. sources.sh --functions-only`: clone_pinned and ioq3_game alone.
[ "${1:-}" != --functions-only ] || return 0

if [ -z "${IOQ3_SRC:-}" ]; then
    IOQ3_SRC=$HOME/ioq3-amiga-ogles3 # its repository's name: ~/ioq3-amiga is the 1.x copy's (2026-11-17)
    clone_pinned "$IOQ3_SRC" "$IOQ3_AMIGA_URL" "$IOQ3_AMIGA_COMMIT" || exit 1
fi
if [ -n "${IOQ3_WANT_UPSTREAM:-}" ] && [ -z "${IOQ3_UP_SRC:-}" ]; then
    IOQ3_UP_SRC=$HOME/ioq3-upstream
    clone_pinned "$IOQ3_UP_SRC" "$IOQ3_UP_URL" "$IOQ3_UP_COMMIT" || exit 1
fi
