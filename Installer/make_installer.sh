#!/bin/bash
# Builds an optimised Jem Harmoniser and packages it as a drag-to-install .dmg
set -euo pipefail
cd "$(dirname "$0")/.."

NAME="Jem Harmoniser"
VERSION=$(sed -n 's/^project(JemHarmoniser VERSION \([0-9.]*\)).*/\1/p' CMakeLists.txt)

# Build
cmake -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --config Release -j

APP="build-release/JemHarmoniser_artefacts/Release/$NAME.app"
[ -d "$APP" ] || APP="build-release/JemHarmoniser_artefacts/$NAME.app"
xattr -cr "$APP"
codesign --force --deep --sign - "$APP"

# Stage
STAGE=$(mktemp -d)
cp -R "$APP" "$STAGE/"
ln -s /Applications "$STAGE/Applications"

# Disk image with a tidy window layout
mkdir -p dist
TMP_DMG="$STAGE.rw.dmg"
DMG="dist/$NAME $VERSION.dmg"
rm -f "$DMG"
hdiutil create -volname "$NAME" -srcfolder "$STAGE" -ov -format UDRW "$TMP_DMG" >/dev/null
MOUNT=$(hdiutil attach -readwrite -noverify -noautoopen "$TMP_DMG" | awk -F'\t' '/\/Volumes\//{print $NF}')

osascript <<OSA || true
tell application "Finder"
  tell disk "$NAME"
    open
    set current view of container window to icon view
    set toolbar visible of container window to false
    set statusbar visible of container window to false
    set bounds of container window to {200, 200, 760, 520}
    set viewOptions to icon view options of container window
    set arrangement of viewOptions to not arranged
    set icon size of viewOptions to 112
    set position of item "$NAME.app" of container window to {150, 150}
    set position of item "Applications" of container window to {410, 150}
    update without registering applications
    delay 1
    close
  end tell
end tell
OSA

sync
hdiutil detach "$MOUNT" >/dev/null
hdiutil convert "$TMP_DMG" -format UDZO -imagekey zlib-level=9 -o "$DMG" >/dev/null
rm -rf "$STAGE" "$TMP_DMG"

echo "Installer ready: $DMG"
open -R "$DMG"
