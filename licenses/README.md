# Software inside KindleDrop

KindleDrop itself is under the MIT License, see `LICENSE`. The finished app also contains:

| Software | Version | License | Source |
|---|---|---|---|
| [libmtp](https://libmtp.sourceforge.net) | 1.1.23 | LGPL 2.1 or later, `LGPL-2.1.txt` | https://github.com/libmtp/libmtp |
| [libusb](https://libusb.info) | 1.0.30 | LGPL 2.1 or later, `LGPL-2.1.txt` | https://github.com/libusb/libusb/releases/tag/v1.0.30 |
| [Blood](https://github.com/anomalyco/blood) runtime and `ui` packages | 0.0.25 | MIT, `Blood-LICENSE.txt`; parts under other licenses, `Blood-THIRD-PARTY-NOTICES.md` | https://github.com/anomalyco/blood |

libmtp and libusb are the unmodified static libraries from Homebrew. To use other versions of them, put your own `libmtp.a` and `libusb-1.0.a` where `vendor.sh` takes them from, and run `./bundle.sh`; everything needed to build the app again is in this repository.
