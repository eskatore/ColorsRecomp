#!/bin/bash
# Builds the iPhone app and, with --install, puts it on a connected device.
#
# Build the Mac version first: it translates the game's code from your own disc.
# The app then contains that code, so keep it on your own devices.
#
#   tools/build_ios.sh --team TEAMID [--install DEVICE] [--copy-game] [--textures DIR]
#
# --copy-game copies game/ to the app's folder, needed once.
# --textures copies a texture pack for SNCE8P there.
set -euo pipefail
cd "$(dirname "$0")/.."
root=$PWD

team="" device="" bundle="" copy_game="" textures="" jobs=8 out=build-ios/app
while [ $# -gt 0 ]; do
    case $1 in
        --team) team=$2; shift 2 ;;
        --install) device=$2; shift 2 ;;
        --bundle-id) bundle=$2; shift 2 ;;
        --copy-game) copy_game=1; shift ;;
        --textures) textures=$2; shift 2 ;;
        --jobs) jobs=$2; shift 2 ;;
        *) sed -n '2,11p' "$0"; exit 1 ;;
    esac
done
[ -n "$team" ] || { echo "--team is required (developer.apple.com > Membership)"; exit 1; }
for part in cert.bin disc files sys/main.dol ticket.bin tmd.bin; do
    [ -z "$copy_game" ] || [ -e "game/$part" ] ||
        { echo "game/$part is missing: extract the entire data partition"; exit 1; }
done
bundle=${bundle:-io.github.$(echo "$team" | tr 'A-Z' 'a-z').sonic-colors}
module=gSNCE8P_recomp
generated=build-mac/module-generated
[ -d "$generated" ] || { echo "$generated is missing: run tools/build_mac.sh first"; exit 1; }

target=(-G Ninja -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_SYSTEM_PROCESSOR=arm64 -DCMAKE_OSX_SYSROOT=iphoneos
        -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=17.0 -DCMAKE_BUILD_TYPE=Release)
[ -f build-ios/build.ninja ] || cmake -S . -B build-ios "${target[@]}" -DCOLORS_RUNTIME_ONLY=ON \
    -DMODERNGEKKO_ENABLE_DOLPHIN_RUNTIME=ON -DMODERNGEKKO_ENABLE_DYNAMIC_MODULES=ON \
    -DMODERNGEKKO_ENABLE_DOLPHIN_TESTS=OFF -DMODERNGEKKO_ENABLE_DISC_TOOL=OFF -DBUILD_TESTING=OFF \
    -DENABLE_VULKAN=OFF -DUSE_BUNDLED_MOLTENVK=OFF -DMACOS_CODE_SIGNING=OFF \
    -DMODERNGEKKO_REQUIRED_DISC_ID=SNCE8P
[ -f build-ios-module/build.ninja ] || cmake -S src/module -B build-ios-module "${target[@]}" \
    -DCMAKE_C_FLAGS=-mcpu=apple-a15 -DGAME_ID=SNCE8P -DCOLORS_MODULE_TARGET=$module \
    -DCOLORS_TEMPLATE_DIR="$root/vendor/dolphin/module-template" \
    -DCOLORS_BATCH_SOURCE="$root/src/module/batch_dispatch.c" \
    -DCOLORS_HLE_SOURCE="$root/src/module/cpk_hle.c" \
    -DCHASSIS_ABI_DIR="$root/vendor/dolphin/Source/Core/Core/PowerPC/StaticRecomp" \
    -DGENERATED_DIR="$root/$generated" -DGXRUNTIME_DIR="$root/vendor/dolphin/GXRuntime" \
    -DRECOMPCORE_MODULE_OPT_LEVEL=2
cmake --build build-ios --parallel "$jobs" --target SonicColorsIOS
cmake --build build-ios-module --parallel "$jobs"

app=$out/SonicColors.app
rm -rf "$app"
mkdir -p "$app/Frameworks"
cp build-ios/SonicColors "$app/"
cp "build-ios-module/$module.dylib" "$app/Frameworks/"
strip -S -x "$app/SonicColors" "$app/Frameworks/$module.dylib"
install_name_tool -id "@rpath/$module.dylib" "$app/Frameworks/$module.dylib" 2>/dev/null
cp -R vendor/dolphin/Data/Sys "$app/Sys"
rm -rf "$app/Sys/Themes" "$app/Sys/Profiles"
cp LICENSE "$app/"
sed "s/@BUNDLE_ID@/$bundle/" ios/Info.plist > "$app/Info.plist"

icons=$out/Icons.xcassets
mkdir -p "$icons/AppIcon.appiconset"
icon=ios/icon.png
[ ! -f ios/icon.local.png ] || icon=ios/icon.local.png
cp "$icon" "$icons/AppIcon.appiconset/icon.png"
echo '{"info":{"version":1,"author":"xcode"}}' > "$icons/Contents.json"
echo '{"images":[{"filename":"icon.png","idiom":"universal","platform":"ios","size":"1024x1024"}],"info":{"version":1,"author":"xcode"}}' \
    > "$icons/AppIcon.appiconset/Contents.json"
xcrun actool "$icons" --compile "$app" --platform iphoneos --minimum-deployment-target 17.0 \
    --app-icon AppIcon --target-device iphone --target-device ipad \
    --output-partial-info-plist "$out/icon.plist" >/dev/null
/usr/libexec/PlistBuddy -c "Merge $out/icon.plist" "$app/Info.plist"

# Building an empty app with the same ID makes Xcode create the provisioning profile.
stub=$out/signing
cmake -S ios/signing_stub -B "$stub" -G Xcode -DCMAKE_SYSTEM_NAME=iOS \
    -DBUNDLE_ID="$bundle" -DTEAM="$team" >/dev/null
xcodebuild -project "$stub/ColorsSigning.xcodeproj" -scheme stub -configuration Release \
    -destination generic/platform=iOS -derivedDataPath "$stub/dd" -allowProvisioningUpdates build \
    > "$out/signing.log" 2>&1 || { grep 'error:' "$out/signing.log"; exit 1; }
signed=$(find "$stub" -name stub.app -path '*iphoneos*' | head -1)
cp "$signed/embedded.mobileprovision" "$app/"
codesign -d --entitlements "$out/entitlements.plist" --xml "$signed" 2>/dev/null
identity=$(codesign -dvv "$signed" 2>&1 | sed -n 's/^Authority=\(Apple Development.*\)/\1/p' | head -1)
codesign --force --sign "$identity" "$app/Frameworks/$module.dylib"
codesign --force --sign "$identity" --entitlements "$out/entitlements.plist" \
    --generate-entitlement-der "$app"
codesign --verify --strict "$app"
echo "built $app ($(du -sh "$app" | cut -f1))"

[ -n "$device" ] || exit 0
xcrun devicectl device install app --device "$device" "$app"
copy() {  # SOURCE DESTINATION, relative to the app's data
    xcrun devicectl device copy to --device "$device" --domain-type appDataContainer \
        --domain-identifier "$bundle" --source "$1" --destination "$2"
}
[ -z "$copy_game" ] || copy "$root/game" Documents/game
[ -z "$textures" ] || copy "$textures" Documents/user/Load/Textures/SNCE8P
