#!/bin/sh
# Every test that needs no Kindle, at the same time: sending, the library with deleting and covers, moving, extra copies,
# and the book reader against a pretend Kindle and damaged books, then the window in Blood.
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
# Only kindle_remove.c may delete and only kindle_move.c may copy or make folders on the Kindle.
# Nothing may move, rename or edit what is there.
rules() {
    ! grep -lE 'LIBMTP_Delete[A-Za-z_]*\(' $(ls *.c *.m | grep -v '^kindle_remove.c$') \
        && ! grep -lE 'LIBMTP_(Copy|Create)[A-Za-z_]*\(' $(ls *.c *.m | grep -v '^kindle_move.c$') \
        && ! grep -nE 'LIBMTP_(Move|Set|Truncate|Format|BeginEdit|SendPartial)[A-Za-z_]*\(' *.c *.m && echo "rules: ok"
}
window() { blood test; }

bad=0
for t in sender library mover extras parser rules window; do { $t >"build/$t.log" 2>&1; echo $? >"build/$t.exit"; } & done
wait
for t in sender library mover extras parser rules window; do
    if [ "$(cat "build/$t.exit")" = 0 ]; then echo "$t: $(tail -1 "build/$t.log")"; else echo "$t FAILED:"; tail -40 "build/$t.log"; bad=1; fi
done
exit $bad
