# KindleDrop

[![BloodPkg](https://bloodpkg.org/badge/shekarsiri/kindledrop.svg)](https://bloodpkg.org/pkg/shekarsiri/kindledrop/)

A native Mac app for the books on a Kindle Scribe connected by USB, written in the [Blood programming language](https://blood-lang.org). Browse them by cover, send new ones, sort them into folders, clean up duplicates, and delete books with a way back.

**[Download KindleDrop for Mac](https://github.com/shekarsiri/kindledrop/releases/latest/download/KindleDrop.dmg)** (1.3 MB, Apple silicon, macOS 26 or newer). macOS asks for one extra step the first time, see [Install](#install).

![The library, with one book selected](docs/library.png)

- **Browse** by cover or as a list; search, filter by format or folder, and open a series to see which numbers are missing.
- **Send** books by dropping them on the window. Each copy is read back and compared byte for byte.
- **Convert** EPUB books, which a Kindle doesn't show when they come by USB, to AZW3: by itself when you send one, or with "Make readable on Kindle" for those already there.
- **Move** several books to another folder at once. Books you've started reading stay where they are, so you keep your place.
- **Clean up** identical copies, or compare two versions of a book and keep one.
- **Repair** books saved with the wrong ending, such as `Dune.epub.txt`, which the Kindle opens as plain text.
- **Delete** with a checked copy on your Mac first, and put books back where they came from.
- **Find books the Kindle hides** because they are outside its `documents` folder, and move them in.

| | |
|---|---|
| ![Moving books to a folder](docs/move.png) | ![A series with a missing book](docs/series.png) |

It works only with files on the device: no account, no network, and no removal of copy protection.

## Install

You need a Mac with Apple silicon and macOS 26 or newer. The app was made with and tested on one Kindle Scribe; other Kindles that connect by MTP (they don't appear as a disk in Finder) may work but are untested. Older Kindles that appear as a disk are not supported.

1. Download [KindleDrop.dmg](https://github.com/shekarsiri/kindledrop/releases/latest/download/KindleDrop.dmg), open it, and drag KindleDrop to Applications. The [latest release](../../releases/latest) also has a zip.
2. The app isn't notarized by Apple, so macOS blocks it the first time. Open it once, then choose **Open Anyway** under System Settings, Privacy & Security.
3. Connect the Kindle and unlock it. Close other apps that use it, such as Calibre, Android File Transfer or Send to Kindle: only one can at a time.

This is a young app that can delete files. Keep your own copy of books you can't replace.

Keys: arrows to move between books, ⌘F search, ⌘O send books, ⌘R read the Kindle again, ⌘⌫ delete (asks first), ⌘A select all, Escape to step back. ⌘-click or ⇧-click selects several books.

## Made with Blood

[Blood](https://github.com/anomalyco/blood) is a young general-purpose language that compiles to native code. KindleDrop is a complete desktop app in it, in case you want to see what one looks like:

- **The whole window is Blood**, about 4,500 lines using its `ui` package: covers, lists, dialogs, search, keyboard and dark mode. There is no web view, and the finished program is 3.6 MB.
- **The Kindle is a service.** The app reaches it only through `Device` in `device.blood`. The tests swap in a pretend Kindle that can fail, stay locked or be unplugged, and they click the real buttons.
- **Screens are drawn without a window.** `shots.sh` renders every screen to an image, which is how the pictures above were made.
- **So is the converter**, about 1,600 lines: the zip, the web pages, the pictures and the AZW3 file. A strange book is a good test of a language that checks every index.
- **C where it helps.** About 3,100 lines of C and Objective-C talk to libmtp and macOS, called from Blood through its foreign function interface.

Good places to start reading: `app.blood` for what each action does, `view.blood` for the window, and `window_tests.blood` for the tests. Blood is still pre-alpha and changes often, so this project is pinned to version 0.0.25.

## Build it yourself

You need [Blood](https://github.com/anomalyco/blood) 0.0.25, Xcode Command Line Tools and `brew install libmtp`.

```sh
./bundle.sh                  # builds build/KindleDrop.app
tests/run.sh                 # every test; needs no Kindle
./release.sh                 # tests, builds and packs the disk image and zip for a release
./shots.sh FOLDER            # draws every screen with sample books (build kindledrop_blood.preview.main first)
```

An app you build runs on the macOS version its Homebrew libraries were made for, or newer. Changes that touch the Kindle need a test with the pretend one in `tests/`. For a check on a real Kindle, `trial.blood` changes only files named "KindleDrop Test …".

## What it can change on the Kindle

- **Sending** adds a book to `documents/Downloads`, or to the folder you choose. It never overwrites a file. Each copy is read back and compared byte for byte before it says "checked".
- **Converting** needs no other program. It makes an AZW3 on the Mac, in a second copy of the app so that a strange book can't close the window, and sends that; an EPUB that is already on the Kindle stays there. The Kindle may list a converted book under Documents instead of Books. Text, chapters, links, pictures and styles are kept; embedded fonts and SVG drawings are not. A book with copy protection, or with a damaged page, is refused.
- **A copy that stopped part way** is removed when you try again, but only if the app noted starting that very copy, and the file is exactly the beginning of the book being sent.
- **Deleting** first copies the book to `~/KindleDrop/Deleted Books` and compares it with the Kindle, then deletes that one file. The app notes which folder it came from, and "Put back" on the Deleted books page returns it there, then moves the Mac copy to the Mac's Bin. Books deleted before version 0.4.0 have no such note and go to `documents/Downloads`. Only `kindle_remove.c` contains code that can delete, and only `kindle_move.c` can copy within the Kindle or make folders; `tests/run.sh` checks both.
- **Making books readable** moves books from outside `documents`, which the Kindle doesn't show, to a folder in `documents` with the same name. The Kindle refuses to move files itself, so the app has it copy the book, compares every byte, and only then removes the original. Of several copies, one is moved; the others stay. A move that was interrupted is remembered and can be finished.
- **Moving books to another folder** inside `documents` works the same way, and can make a new folder. A book with a reading place, highlights or handwriting stays where it is, because the Kindle ties those to the file; each book is checked again just before it would move.
- **Repairing a wrong ending** (`Dune.epub.txt`) copies the book to the Mac, checks that it really is what the name says, sends it back under the right name, and only then deletes the old one, with a copy in `~/KindleDrop/Deleted Books`.
- **Cleaning up identical copies** keeps one copy of each book: the one with notes or a reading place, otherwise one in `documents`, otherwise the tidier name. A book that is only outside `documents` is moved there first. Each extra copy is compared with the kept one, byte for byte, and then deleted for good: it is *not* saved on the Mac. If they differ, both stay. The same file under another format (`Dune.epub.txt`) is not an identical copy; you choose between those. A copy with notes or a reading place is never removed this way.
- **Choosing between versions** (another format or edition) saves the others to `~/KindleDrop/Deleted Books` and then deletes them, like any other delete.

No file is renamed or edited in place on the Kindle, and files on the Mac are opened read-only.

"Look identical" on the Duplicates page means the same size and the same samples from the beginning, middle and end; or the same size and name; the whole files are only compared in a clean-up. The Kindle doesn't show books outside its `documents` folder, so the app marks those.

Series come from the file and folder names, or from inside the book. Their names are tidied only in the window. Up to five missing numbers are named; more are counted, up to the highest one on the Kindle. Two files that a clean-up compared and found different are remembered and no longer shown as copies.

## Where things are kept

| Place | What |
|---|---|
| `~/Library/Application Support/KindleDrop` | The list of books, so the app opens at once |
| `~/Library/Caches/KindleDrop` | Covers and titles read from the books; safe to delete |
| `~/KindleDrop/Deleted Books` | Copies of deleted books; the app moves one to the Mac's Bin only when you put it back or press its bin |

## Files

| File | What it does |
|---|---|
| `kindle_usb.c` | Opens the Kindle, and holds the lock that lets one job use it at a time |
| `kindle_reader.c`, `kindle_list.c` | Read the library in the background, and keep it on the Mac |
| `kindle_sender.c`, `kindle_remove.c` | Copy a book and check it; save a copy or delete |
| `kindle_move.c` | Move a book into or inside `documents` |
| `kindle_extras.c` | Compare identical copies and remove the extra ones |
| `kindle_traces.c` | Find which books have a reading place, highlights or handwriting |
| `kindle_details.c`, `book_parse.c` | Covers, titles and authors from inside the books |
| `convert.blood`, `epub.blood`, `page.blood`, `azw3.blood` | Make an AZW3 from an EPUB: the pages, styles, pictures and links; the zip and its lists; reading web pages, broken ones too; and writing the file |
| `mac_files.c`, `mac_window.m` | Where files go on the Mac; drops, the Mac's Bin, held keys, light or dark, remembered choices |
| `mac_deleted.c` | Notes where deleted books came from; the place for repairs |
| `device.blood` | Connects Blood to the C code through a `Device` service that tests replace |
| `names.blood`, `library.blood`, `duplicates.blood`, `series.blood` | Titles from file names; search, filters and order; the same book twice, which copy stays, and books to move; series |
| `app.blood` | What the window remembers and what each action does |
| `view.blood`, `shelf.blood`, `main.blood` | Draw the window, draw the books, and run the app |
| `probe.blood`, `trial.blood` | Print the library; try sending, moving, cleaning up and deleting on a real Kindle with "KindleDrop Test" files |
| `convert_try.blood` | Convert files, or damaged ones, without the window |
| `preview.blood`, `shots.sh` | Draw the screens to images |
| `design/icon.m` | Draws the app icon |

## License

[MIT](LICENSE). The app contains libmtp and libusb, both under the LGPL 2.1, and parts of Blood; see [licenses](licenses/README.md).

KindleDrop is not made, endorsed or supported by Amazon. Kindle and Kindle Scribe are trademarks of Amazon.com, Inc. or its affiliates.
