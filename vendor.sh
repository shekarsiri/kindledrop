#!/bin/sh
# Copies the two libraries that talk to the Kindle into vendor/, so the app carries them inside.
set -e
cd "$(dirname "$0")"
brew=$(brew --prefix 2>/dev/null || echo /opt/homebrew)
mkdir -p vendor
for f in libmtp/lib/libmtp.a libusb/lib/libusb-1.0.a; do
    [ -f "$brew/opt/$f" ] || { echo "Missing $brew/opt/$f. Run: brew install libmtp"; exit 1; }
    cp -f "$brew/opt/$f" vendor/
done
