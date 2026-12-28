#!/bin/sh
# Tests, builds the app, and packs it for a GitHub release: build/KindleDrop.dmg and
# build/KindleDrop-VERSION-arm64.zip.
set -e
cd "$(dirname "$0")"
tests/run.sh
./bundle.sh
./dmg.sh
version=$(sed -n 's/^ *version: "\(.*\)".*/\1/p' package.blood | head -1)
zip="KindleDrop-$version-$(uname -m).zip"
rm -f "build/$zip"
ditto -c -k --norsrc --keepParent build/KindleDrop.app "build/$zip"
(cd build && shasum -a 256 "$zip" | tee "$zip.sha256")
