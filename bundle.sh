#!/bin/sh
# Builds build/KindleDrop.app, which needs neither Homebrew nor Terminal to run.
set -e
cd "$(dirname "$0")"
PATH="$HOME/.blood/bin:$PATH"
./vendor.sh
mkdir -p build
blood build kindledrop_blood.main -o build/kindledrop --release
app=build/KindleDrop.app
set_=build/KindleDrop.iconset
rm -rf "$app" "$set_"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources" "$set_"
cc -fobjc-arc design/icon.m -framework AppKit -o build/icon
for n in 16 32 128 256 512; do
    build/icon $n "$set_/icon_${n}x${n}.png"
    build/icon $((n * 2)) "$set_/icon_${n}x${n}@2x.png"
done
iconutil -c icns "$set_" -o "$app/Contents/Resources/KindleDrop.icns"
cp build/kindledrop "$app/Contents/MacOS/KindleDrop"
mkdir -p "$app/Contents/Resources/licenses"
cp LICENSE licenses/* "$app/Contents/Resources/licenses/"
version=$(sed -n 's/^ *version: "\(.*\)".*/\1/p' package.blood | head -1)
# The oldest macOS this can run on is the one its libraries were built for.
oldest=$(for a in vendor/*.a build/kindledrop; do otool -l "$a"; done | awk '/minos/ {print $2}' | sort -V | tail -1)
cat >"$app/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
    <key>CFBundleName</key><string>KindleDrop</string>
    <key>CFBundleDisplayName</key><string>KindleDrop</string>
    <key>CFBundleIdentifier</key><string>app.kindledrop.mac</string>
    <key>CFBundleExecutable</key><string>KindleDrop</string>
    <key>CFBundleIconFile</key><string>KindleDrop</string>
    <key>CFBundlePackageType</key><string>APPL</string>
    <key>CFBundleShortVersionString</key><string>$version</string>
    <key>CFBundleVersion</key><string>$version</string>
    <key>LSMinimumSystemVersion</key><string>$oldest</string>
    <key>LSApplicationCategoryType</key><string>public.app-category.utilities</string>
    <key>NSHighResolutionCapable</key><true/>
    <key>NSSupportsAutomaticGraphicsSwitching</key><true/>
</dict></plist>
PLIST
plutil -lint "$app/Contents/Info.plist"
codesign --force --sign - "$app"
codesign --verify --strict "$app"
# Everything it loads must come with macOS.
if otool -L "$app/Contents/MacOS/KindleDrop" | tail -n +2 | grep -vE '^\s+(/usr/lib|/System)/'; then echo "Loads something that isn't part of macOS"; exit 1; fi
echo "Built $app $version, for macOS $oldest or newer"
