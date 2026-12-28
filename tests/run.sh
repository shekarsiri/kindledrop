#!/bin/sh
# Every test that needs no Kindle, at the same time: sending, the library with deleting and covers, moving, extra copies,
# the converter from EPUB, and the book reader against a pretend Kindle and damaged books, then the window in Blood.
cd "$(dirname "$0")/.." || exit 1
PATH="$HOME/.blood/bin:$PATH"
[ -f vendor/libmtp.a ] || ./vendor.sh || exit 1
mkdir -p build
C="-std=gnu17 -Wall -Wextra -Wno-unused-function -g -fsanitize=address,undefined -I/opt/homebrew/include"
L="-lxml2 -lz -framework CoreGraphics -framework ImageIO -framework CoreFoundation -framework IOKit"
K="kindle_usb.c kindle_list.c kindle_remove.c mac_files.c mac_deleted.c"
python3 tests/make_books.py build/books || exit 1

sender() { cc $C tests/sender_test.c $K kindle_sender.c kindle_move.c kindle_traces.c kindle_details.c book_parse.c $L -o build/sender_test && build/sender_test; }
mover() { cc $C tests/move_test.c $K kindle_move.c kindle_traces.c kindle_details.c book_parse.c $L -o build/move_test && build/move_test; }
extras() { cc $C tests/extras_test.c $K kindle_extras.c kindle_traces.c $L -o build/extras_test && build/extras_test; }
library() { cc $C tests/library_test.c $K kindle_reader.c kindle_details.c book_parse.c $L -o build/library_test && build/library_test build/books/meta.epub; }
parser() { cc $C tests/parse_test.c book_parse.c $L -o build/parse_test && build/parse_test build/books 1 400; }
# Converts sample books, each twice, which must give the same; reads them back with a reader that shares no code with it,
# and with the app's own; checks that bad books are refused; and then tries thousands of damaged ones.
converter() {
    c=build/convert_try d=build/books
    blood build kindledrop_blood.convert_try.main -o $c --release || return 1
    for b in whole plain meta page; do
        $c books $d/$b.epub $d/$b.made.azw3 && $c apart $d/$b.epub $d/$b.again.azw3 && cmp $d/$b.made.azw3 $d/$b.again.azw3 || return 1
    done
    refused() { rm -f $d/none.azw3; said=$($c $1 "$d/$2" $d/none.azw3); case $said in *"$3"*) [ ! -e $d/none.azw3 ];; *) false;; esac || { echo "$2 was not refused with '$3': $said"; return 1; }; }
    for how in books apart; do
        refused $how locked.epub "copy protection" && refused $how missing.epub damaged && refused $how cut.epub damaged && refused $how book.azw3 damaged && refused $how "not there.epub" open || return 1
    done
    # A program that is no longer where it was can't start its second one, and must say so.
    cp $c build/moved_try; build/moved_try apart $d/plain.epub $d/none.azw3 1000 >build/moved.log & sleep 0.4; rm build/moved_try; wait $!
    grep -q "Couldn’t start" build/moved.log || { echo "moved: $(cat build/moved.log)"; return 1; }
    cc $C tests/parse_test.c book_parse.c $L -o build/made_test && build/made_test made $d whole.made.azw3 || return 1
    for s in 1 2 3; do { $c damage $d/loose.epub $s 1000 >build/damage$s.log 2>&1 || echo "stopped by a damaged book: seed $s"; } & done; wait
    cat build/damage[123].log; for s in 1 2 3; do grep -q 'damaged books tried' build/damage$s.log || return 1; done
    for b in whole plain; do cp $d/$b.made.azw3 $d/$b.azw3; done
    python3 tests/check_azw3.py $d $d whole plain
}
# Only kindle_remove.c may delete and only kindle_move.c may copy or make folders on the Kindle.
# Nothing may move, rename or edit what is there.
rules() {
    ! grep -lE 'LIBMTP_Delete[A-Za-z_]*\(' $(ls *.c *.m | grep -v '^kindle_remove.c$') \
        && ! grep -lE 'LIBMTP_(Copy|Create)[A-Za-z_]*\(' $(ls *.c *.m | grep -v '^kindle_move.c$') \
        && ! grep -nE 'LIBMTP_(Move|Set|Truncate|Format|BeginEdit|SendPartial)[A-Za-z_]*\(' *.c *.m && echo "rules: ok"
}
window() { blood test; }

bad=0
for t in sender library mover extras parser converter rules window; do { $t >"build/$t.log" 2>&1; echo $? >"build/$t.exit"; } & done
wait
for t in sender library mover extras parser converter rules window; do
    if [ "$(cat "build/$t.exit")" = 0 ]; then echo "$t: $(tail -1 "build/$t.log")"; else echo "$t FAILED:"; tail -40 "build/$t.log"; bad=1; fi
done
exit $bad
