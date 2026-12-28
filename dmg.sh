#!/bin/sh
# Packs build/KindleDrop.app as build/KindleDrop.dmg: a window with the app next to Applications.
set -e
cd "$(dirname "$0")"
work=$(mktemp -d)
at="$work/disk"
trap 'hdiutil detach -quiet "$at" 2>/dev/null || true; rm -rf "$work"' EXIT
mkdir "$work/files" "$at"
ditto --norsrc build/KindleDrop.app "$work/files/KindleDrop.app"
ln -s /Applications "$work/files/Applications"
hdiutil create -quiet -volname KindleDrop -srcfolder "$work/files" -fs HFS+ -format UDRW -size 20m "$work/draft.dmg"
hdiutil attach -quiet -nobrowse -noautoopen -mountpoint "$at" "$work/draft.dmg"
# Finder arranges the icons. Without permission to ask Finder, the window is only less tidy.
perl -e 'alarm 25; exec @ARGV' osascript - "$at" >/dev/null <<'SCRIPT' || echo "Icons not arranged"
on run argv
    set disk_ to POSIX file (item 1 of argv) as alias
    tell application "Finder"
        open disk_
        set w to container window of disk_
        set current view of w to icon view
        set toolbar visible of w to false
        set statusbar visible of w to false
        set bounds of w to {200, 200, 740, 540}
        set o to icon view options of w
        set arrangement of o to not arranged
        set icon size of o to 112
        set text size of o to 13
        set position of item "KindleDrop.app" of disk_ to {145, 140}
        set position of item "Applications" of disk_ to {395, 140}
        update disk_
        delay 2
        close w
    end tell
end run
SCRIPT
rm -rf "$at/.fseventsd" "$at/.Trashes"
sync
# Finder can hold the disk for a moment longer.
tries=0
until hdiutil detach -quiet "$at"; do
    tries=$((tries + 1))
    [ $tries -lt 6 ] || { echo "The disk is still in use"; exit 1; }
    sleep 2
done
rm -f build/KindleDrop.dmg
hdiutil convert -quiet "$work/draft.dmg" -format UDZO -imagekey zlib-level=9 -o build/KindleDrop.dmg
(cd build && shasum -a 256 KindleDrop.dmg | tee KindleDrop.dmg.sha256)
