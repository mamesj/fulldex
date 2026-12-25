#!/usr/bin/env bash
# Builds the DS games' program for the PS Vita: DSVita (https://github.com/Grarak/DSVita, GPL-3.0) at a fixed commit,
# with patches/dsvita.patch (started from FullDex's list, FullDex's saves, its widescreen layout).
#
#   tools/vita/build-ds.sh     (tools/vita/build.sh runs it)
#
# The result: build-vita/dsvita.self. Needs, beside what build.sh needs:
#   - Rust's nightly of 2025-09-28 with rust-src, the one DSVita names (rustup toolchain install nightly-2025-09-28
#     --component rust-src);
#   - clang 21 with lld and clang-format (clang-21, clang++-21, llvm-ar-21, ld.lld, clang-format) and libclang 18,
#     with LIBCLANG_PATH the folder of the second;
#   - in VitaSDK: vdpm install imgui vitaShaRK libmathneon taihen openssl-1.1.1 SceShaccCgExt curl zstd zlib
# Options:
#   DSVITA=folder        DSVita with the patch applied (default: fetched into build-vita-deps/)
#   DSVITA_CARGO="..."   more arguments for cargo (a --config file, for a computer without git access)
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
export VITASDK="${VITASDK:-/usr/local/vitasdk}"
export PATH="$VITASDK/bin:$PATH"
COMMIT="$(tr -d '[:space:]' < "$HERE/tools/vita/patches/dsvita.commit")"
PATCH="$HERE/tools/vita/patches/dsvita.patch"
fail() { printf '\nerror: %s\n' "$*" >&2; exit 1; }

for tool in git cargo clang-21 clang++-21 llvm-ar-21 clang-format cmake make; do
    command -v "$tool" >/dev/null || fail "$tool is not installed: see the top of tools/vita/build-ds.sh"
done
for lib in libimgui.a libvitashark.a libmathneon.a libtaihen_stub.a libssl.a libSceShaccCgExt.a; do
    [ -f "$VITASDK/arm-vita-eabi/lib/$lib" ] || fail "VitaSDK has no $lib: see the top of tools/vita/build-ds.sh"
done

if [ -z "${DSVITA:-}" ]; then
    HASH="$(git hash-object "$PATCH")"
    DSVITA="$HERE/build-vita-deps/dsvita-${COMMIT:0:10}-${HASH:0:10}"
    if [ ! -d "$DSVITA" ]; then
        rm -rf "$DSVITA.part"
        git init -q "$DSVITA.part"
        git -C "$DSVITA.part" remote add origin https://github.com/Grarak/DSVita.git
        git -C "$DSVITA.part" fetch -q --depth 1 origin "$COMMIT"
        git -C "$DSVITA.part" checkout -q --force FETCH_HEAD
        git -C "$DSVITA.part" submodule update -q --init --depth 1
        git -C "$DSVITA.part" apply "$PATCH"
        mv "$DSVITA.part" "$DSVITA"
    fi
fi
[ -f "$DSVITA/src/fulldex.rs" ] || fail "no DSVita with FullDex's patch in $DSVITA"

cd "$DSVITA"
export OPENSSL_DIR="$VITASDK/arm-vita-eabi" OPENSSL_STATIC=1 PKG_CONFIG_ALLOW_CROSS=1
# (Those of DSVita's own releases, .github/workflows/rust.yml.)
export RUSTFLAGS="-Zlocation-detail=none -Zfmt-debug=none -Clto=fat -Zub-checks=no -Zsaturating-float-casts=no -Ztrap-unreachable=no -Zmir-opt-level=4"
# shellcheck disable=SC2086
cargo ${DSVITA_CARGO:-} build --target armv7-sony-vita-newlibeabihf --release -Zbuild-std=std,core,panic_abort,alloc

OUT="$HERE/build-vita"
mkdir -p "$OUT"
arm-vita-eabi-strip -g -o "$OUT/dsvita.elf" target/armv7-sony-vita-newlibeabihf/release/dsvita.elf
vita-elf-create "$OUT/dsvita.elf" "$OUT/dsvita.velf"
# (The authority DSVita asks for in its Cargo.toml: it makes code as it runs, with the kubridge plugin.)
vita-make-fself -a 0x2800000000000001 -na -c "$OUT/dsvita.velf" "$OUT/dsvita.self"
