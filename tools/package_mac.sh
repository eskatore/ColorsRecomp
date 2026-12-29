#!/bin/bash
# Packs the finished Mac build into dist/Colors Recompiled.app.
#
# The app contains the game's translated code from your own disc, so keep it on
# your own devices.
#
#   tools/package_mac.sh [--sign IDENTITY] [--copy-game] [--textures DIR]
#
# --copy-game puts game/ where the app looks for it, so that it no longer needs
# this folder. --textures does the same with a texture pack for SNCE8P. On APFS
# both are clones and take no extra space.
set -euo pipefail
cd "$(dirname "$0")/.."

identity=- copy_game="" textures=""
while [ $# -gt 0 ]; do
    case $1 in
        --sign) identity=$2; shift 2 ;;
        --copy-game) copy_game=1; shift ;;
        --textures) textures=$2; shift 2 ;;
        *) sed -n '2,12p' "$0"; exit 1 ;;
    esac
done
for part in cert.bin disc files sys/main.dol ticket.bin tmd.bin; do
    [ -z "$copy_game" ] || [ -e "game/$part" ] ||
        { echo "game/$part is missing: extract the entire data partition"; exit 1; }
done
build=build-mac/moderngekko-build
module=build-mac/module-build/gSNCE8P_recomp.dylib
app="dist/Colors Recompiled.app"
user="${XDG_DATA_HOME:-$HOME/.local/share}/ColorsRecomp"
for file in "$build/ModernGekko" "$build/ColorsRecomp" "$module"; do
    [ -f "$file" ] || { echo "$file is missing: run tools/build_mac.sh first"; exit 1; }
    if otool -L "$file" | grep -qE '/opt/homebrew|/usr/local'; then
        echo "$file depends on Homebrew and would not start elsewhere"; exit 1
    fi
done

rm -rf "$app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
cp mac/Info.plist "$app/Contents/Info.plist"
cp "$build/ModernGekko" "$app/Contents/MacOS/SonicColors"
cp "$build/ColorsRecomp" "$module" "$app/Contents/MacOS/"
cp -R vendor/dolphin/Data/Sys "$app/Contents/Resources/Sys"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
icon=ios/icon.png
[ ! -f ios/icon.local.png ] || icon=ios/icon.local.png
swift mac/make_icon.swift "$icon" "$work/icon.png"
mkdir "$work/AppIcon.iconset"
for size in 16 32 128 256 512; do
    sips -z $size $size "$work/icon.png" --out "$work/AppIcon.iconset/icon_${size}x$size.png" >/dev/null
    sips -z $((size * 2)) $((size * 2)) "$work/icon.png" \
        --out "$work/AppIcon.iconset/icon_${size}x$size@2x.png" >/dev/null
done
iconutil -c icns "$work/AppIcon.iconset" -o "$app/Contents/Resources/AppIcon.icns"

codesign --force --sign "$identity" "$app/Contents/MacOS/gSNCE8P_recomp.dylib"
codesign --force --sign "$identity" "$app/Contents/MacOS/ColorsRecomp"
codesign --force --sign "$identity" "$app"
codesign --verify --strict "$app"

if [ -n "$copy_game" ] && [ ! -e "$user/Game" ]; then
    mkdir -p "$user"
    cp -Rc game "$user/Game" 2>/dev/null || cp -R game "$user/Game"
fi
if [ -n "$textures" ] && [ ! -e "$user/Load/Textures/SNCE8P" ]; then
    mkdir -p "$user/Load/Textures"
    cp -Rc "$textures" "$user/Load/Textures/SNCE8P" 2>/dev/null ||
        cp -R "$textures" "$user/Load/Textures/SNCE8P"
fi
echo "$app"
