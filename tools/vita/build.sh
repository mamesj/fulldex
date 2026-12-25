#!/usr/bin/env bash
# Builds FullDex for the PS Vita: the DS and the GBA games, no ROM needed.
#
#   tools/vita/build.sh
#
# The result: build-vita-dist/pokemon-ds-wide-vita.vpk (a release's name for it: the installed program looks for it there
# to update itself), to install with VitaShell on a Vita (or PS TV) with homebrew, and its SHA256SUMS.txt.
# docs/howto/HOW-TO-VITA.txt is for the player.
#
# Needs Linux or WSL2 with git, CMake, Ninja and Python 3, and VitaSDK (https://vitasdk.org) in $VITASDK (default
# /usr/local/vitasdk) with SDL2: vdpm install sdl2 curl zstd openssl-1.1.1 zlib. Its usual hard-float SDK, not a softfp one. Options:
#   NO_DS=1            without the DS games (their program needs Rust and clang: build-ds.sh)
#   GBAW_MGBA=folder   mGBA with gba/patches/mgba-wide.patch applied (default: fetched into build-vita-deps/)
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$HERE"
export VITASDK="${VITASDK:-/usr/local/vitasdk}"
export PATH="$VITASDK/bin:$PATH"
BUILD="$HERE/build-vita"
DIST="$HERE/build-vita-dist"

say() { printf '\n== %s\n' "$*"; }
fail() { printf '\nerror: %s\n' "$*" >&2; exit 1; }

for tool in git cmake ninja python3; do
    command -v "$tool" >/dev/null || fail "$tool is not installed (Ubuntu: sudo apt install git cmake ninja-build python3)"
done
[ -f "$VITASDK/share/vita.toolchain.cmake" ] || fail "no VitaSDK in $VITASDK: install it (https://vitasdk.org) and set VITASDK"
[ -f "$VITASDK/arm-vita-eabi/lib/libSDL2.a" ] || fail "VitaSDK has no SDL2: vdpm install sdl2"

if [ -z "${GBAW_MGBA:-}" ]; then
    # The folder's name has the commit and the patch in it, so that a change of either fetches it again.
    COMMIT="$(tr -d '[:space:]' < gba/patches/mgba.commit)"
    PATCH="$(git hash-object gba/patches/mgba-wide.patch)"
    GBAW_MGBA="$HERE/build-vita-deps/mgba-${COMMIT:0:10}-${PATCH:0:10}"
    if [ ! -d "$GBAW_MGBA" ]; then
        say "Fetching mGBA"
        rm -rf "$GBAW_MGBA.part"
        git init -q "$GBAW_MGBA.part"
        git -C "$GBAW_MGBA.part" remote add origin https://github.com/mgba-emu/mgba.git
        git -C "$GBAW_MGBA.part" fetch -q --depth 1 origin "$COMMIT"
        git -C "$GBAW_MGBA.part" checkout -q --force FETCH_HEAD
        git -C "$GBAW_MGBA.part" apply "$HERE/gba/patches/mgba-wide.patch"
        mv "$GBAW_MGBA.part" "$GBAW_MGBA"
    fi
fi
[ -f "$GBAW_MGBA/include/mgba/internal/gba/video.h" ] || fail "no mGBA source in $GBAW_MGBA"

DS=""
if [ -z "${NO_DS:-}" ]; then
    say "Building the DS games' program"
    tools/vita/build-ds.sh
    DS="$BUILD/dsvita.self"
fi

say "Building"
cmake -S tools/vita -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
    -DGBAW_MGBA="$GBAW_MGBA" -DGBAW_PATCHES="$HERE/gba/wide-patches" -DFULLDEX_DSVITA="$DS"
ninja -C "$BUILD"

mkdir -p "$DIST"
cp "$BUILD/fulldex.vpk" "$DIST/pokemon-ds-wide-vita.vpk"
# (The build's time beside its checksum tells an installed FullDex which version is newer: frontend/updater.cpp.)
python3 tools/updater/write_checksums.py "$DIST" --build "pokemon-ds-wide-vita.vpk=$BUILD/fulldex-build-id.txt"
say "Done: $DIST/pokemon-ds-wide-vita.vpk"
