#!/bin/bash
# Builds the Mac app from the extracted disc in game/: translates the game's
# code, compiles it and packs dist/Colors Recompiled.app. Run it again after an
# update, it only repeats what has changed.
#
# The app contains the game's translated code from your own disc, so keep it on
# your own devices.
#
#   tools/build_mac.sh [--copy-game] [--textures DIR] [--sign IDENTITY]
#
# The options are those of tools/package_mac.sh. Use --copy-game the first time.
set -euo pipefail
cd "$(dirname "$0")/.."

case ${1:-} in -h | --help) sed -n '2,11p' "$0"; exit ;; esac
fail() { echo "$*" >&2; exit 1; }

[ "$(uname -sm)" = "Darwin arm64" ] || fail "This needs a Mac with Apple silicon."
xcrun --find swift >/dev/null 2>&1 || fail "Xcode is missing: install it and open it once."
for tool in cmake ninja; do
    command -v $tool >/dev/null || fail "$tool is missing: brew install cmake ninja"
done
[ -f vendor/dolphin/DolRecomp/CMakeLists.txt ] && [ -f vendor/dolphin/Externals/SDL/SDL/CMakeLists.txt ] ||
    fail "Parts of the source are missing: git submodule update --init --recursive"
for part in cert.bin disc files sys/boot.bin sys/main.dol ticket.bin tmd.bin; do
    [ -e "game/$part" ] || fail "game/$part is missing: extract the entire data partition of your disc"
done
id=$(head -c 6 game/sys/boot.bin)
[ "$id" = SNCE8P ] || fail "game/ holds $id, but only the US version (SNCE8P) works."

if [ ! recompiled/generated/generated.h -nt game/sys/main.dol ] ||
    [ ! recompiled/generated/generated.h -nt src/module/hooks.txt ]; then
    echo "== Translating the game's code"
    cmake -S vendor/dolphin/DolRecomp -B build-dolrecomp -DCMAKE_BUILD_TYPE=Release >/dev/null
    cmake --build build-dolrecomp >/dev/null
    build-dolrecomp/dolrecomp --cpu broadway --hooks src/module/hooks.txt \
        game/sys/main.dol SNCE8P recompiled
    touch recompiled/generated/generated.h
fi

echo "== Compiling, about ten minutes the first time"
cmake -S . -B build-mac -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0
cmake --build build-mac

echo "== Packing the app"
tools/package_mac.sh "$@"
