#!/bin/bash
# Records which translated code the game runs, for src/module/SNCE8P.profdata.
#
# Build the Mac version first. This builds a second, slow module and starts the
# game with it. Play the parts that should run fast, then quit the game: the
# profile is written when it ends. Builds after that use the new profile.
#
#   tools/record_profile.sh [more options for ColorsRecomp, such as --load-state FILE]
set -euo pipefail
cd "$(dirname "$0")/.."
root=$PWD
module=gSNCE8P_recomp
build=build-mac/module-profile
generated=build-mac/module-generated
[ -d "$generated" ] || { echo "$generated is missing: build the Mac version first"; exit 1; }

[ -f "$build/build.ninja" ] || cmake -S src/module -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCOLORS_RECORD_PROFILE=ON -DGAME_ID=SNCE8P -DCOLORS_MODULE_TARGET=$module \
    -DCOLORS_TEMPLATE_DIR="$root/vendor/dolphin/module-template" \
    -DCOLORS_BATCH_SOURCE="$root/src/module/batch_dispatch.c" \
    -DCOLORS_HLE_SOURCE="$root/src/module/cpk_hle.c" \
    -DCHASSIS_ABI_DIR="$root/vendor/dolphin/Source/Core/Core/PowerPC/StaticRecomp" \
    -DGENERATED_DIR="$root/$generated" -DGXRUNTIME_DIR="$root/vendor/dolphin/GXRuntime" \
    -DRECOMPCORE_MODULE_OPT_LEVEL=2
cmake --build "$build" --parallel "${JOBS:-8}"

rm -f "$build"/*.profraw
LLVM_PROFILE_FILE="$root/$build/play-%p.profraw" build-mac/moderngekko-build/ColorsRecomp \
    --game game --module "$build/$module.dylib" "$@" || true
# The names of file-local functions contain the path of this folder.
xcrun llvm-profdata merge --no-function=';' -o src/module/SNCE8P.profdata "$build"/*.profraw
echo "src/module/SNCE8P.profdata is new. Build the Mac and iPhone versions again to use it."
