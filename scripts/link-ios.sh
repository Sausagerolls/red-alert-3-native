#!/bin/sh
# Links and signs the iPhone and iPad app from parts compiled by scripts/build-ios.sh.
# usage: BUNDLE_ID=... IDENTITY=... PROFILE=... scripts/link-ios.sh <work folder>
#   CLOUD (optional)  an iCloud container the profile allows, for syncing saved games
#   BUNDLE_ID  an app identifier the profile allows    IDENTITY  your signing certificate    PROFILE  your .mobileprovision file
#   RA3_TITLE (optional)  redalert3 or uprising
set -eu
[ $# -eq 1 ] || { sed -n '2,6p' "$0"; exit 2; }
root=$(cd "$(dirname "$0")/.." && pwd); work=$(cd "$1" && pwd); out=$work/ios; sdk=$(xcrun --sdk iphoneos --show-sdk-path); . "$root/scripts/title.sh"; cd "$root/recomp"; mkdir -p "$out"
rm -f "$out/rt_gles.o"; cc="clang -target arm64-apple-ios17.0 -isysroot $sdk"
for f in runtime/*.c runtime/device.m gfx/*.c ios/*.m; do
  [ "$f" != runtime/gles.c ] || continue   # for Android
  def=; [ "$f" = runtime/main.c ] && def=-Dmain=ra3_main
  o="$out/rt_$(basename "${f%.*}").o"; [ "$o" -nt "$f" ] && [ -z "$(find runtime gfx -name '*.h' -newer "$o")" ] || $cc $def -O1 -g -w -fobjc-arc -Iruntime -Igfx -c "$f" -o "$o"
done
for f in cloud/*.cpp cloud/*.mm; do
  o="$out/rt_$(basename "${f%.*}").o"; [ "$o" -nt "$f" ] && [ -z "$(find cloud -name '*.h' -newer "$o")" ] || $cc -std=c++20 -O1 -g -w -fobjc-arc -Icloud -c "$f" -o "$o"
done
[ -n "${COMPILE_ONLY:-}" ] && exit 0
stage=$(mktemp -d); app="$stage/$NAME.app"; mkdir -p "$app"      # signing needs a disk that keeps extended attributes out of the way
$cc "$out"/gen/*.o "$out"/gen-d3dx/*.o "$out"/rt_*.o -lc++ -framework UIKit -framework Metal -framework QuartzCore -framework AudioToolbox -framework AVFAudio -framework Foundation -framework CoreGraphics -o "$app/RedAlert3"
sed -e "s/BUNDLE_ID/$BUNDLE_ID/" -e "s/>Red Alert 3</>$NAME</g" -e "s|DisplayName</key><string>$NAME<|DisplayName</key><string>$SHORT<|" -e "s/PROGRAM/$PROGRAM/" -e "s/PATCH/$PATCH/" ios/Info.plist > "$app/Info.plist"; cp "$PROFILE" "$app/embedded.mobileprovision"
"$root/scripts/icon-ios.sh" "$root/assets/icons/$ICON.png" "$app"
security cms -D -i "$PROFILE" > "$stage/p.plist" 2>/dev/null; plutil -extract Entitlements xml1 -o "$stage/e.plist" "$stage/p.plist"; team=$(plutil -extract TeamIdentifier.0 raw "$stage/p.plist")
plutil -replace application-identifier -string "$team.$BUNDLE_ID" "$stage/e.plist"; plutil -remove keychain-access-groups "$stage/e.plist" 2>/dev/null || true
for k in icloud-container-identifiers icloud-services ubiquity-container-identifiers icloud-container-environment icloud-container-development-container-identifiers ubiquity-kvstore-identifier; do
  /usr/libexec/PlistBuddy -c "Delete :com.apple.developer.$k" "$stage/e.plist" 2>/dev/null || true
done
if [ -n "${CLOUD:-}" ]; then
  /usr/libexec/PlistBuddy -c "Add :com.apple.developer.icloud-container-identifiers array" -c "Add :com.apple.developer.icloud-container-identifiers:0 string $CLOUD" -c "Add :com.apple.developer.ubiquity-container-identifiers array" -c "Add :com.apple.developer.ubiquity-container-identifiers:0 string $CLOUD" \
    -c "Add :com.apple.developer.icloud-services array" -c "Add :com.apple.developer.icloud-services:0 string CloudDocuments" "$stage/e.plist"
  /usr/libexec/PlistBuddy -c "Add :RA3CloudContainer string $CLOUD" -c "Add :NSUbiquitousContainers dict" -c "Add :NSUbiquitousContainers:$CLOUD dict" -c "Add :NSUbiquitousContainers:$CLOUD:NSUbiquitousContainerIsDocumentScopePublic bool true" \
    -c "Add :NSUbiquitousContainers:$CLOUD:NSUbiquitousContainerName string Red Alert 3 Saves" -c "Add :NSUbiquitousContainers:$CLOUD:NSUbiquitousContainerSupportedFolderLevels string Any" "$app/Info.plist"
fi
xattr -cr "$app"; codesign -f -s "$IDENTITY" --entitlements "$stage/e.plist" --generate-entitlement-der "$app"; echo "Built $app"
