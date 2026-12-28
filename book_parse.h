/* Reads the title, author, series and cover out of a book, fetching only the parts it needs.
 * Knows nothing about the Kindle: `read` can come from a USB device or from a file. */
#ifndef BOOK_PARSE_H
#define BOOK_PARSE_H
#include <CoreGraphics/CoreGraphics.h>
#include <stdint.h>

typedef struct BpSource {
    uint64_t size;
    /* Fills `out`; returns 0 when it can't. */
    int (*read)(void *ctx, uint64_t at, uint32_t len, uint8_t *out);
    void *ctx;
    int broken; /* set when a read failed, so "no cover" is not mistaken for the truth */
} BpSource;

typedef struct { char title[512], author[512], series[256]; uint32_t number; CGImageRef cover; } BpBook;

/* `name` is the file name, whose ending says the format. Release book->cover. */
void bp_read(const char *name, BpSource *src, BpBook *book);
/* 1 when the bytes are of the kind the ending of `name` says; .txt and unknown endings never are. */
int bp_is(const char *name, BpSource *src);
/* A picture from the bytes of a JPEG, PNG or GIF, at most about `most` pixels on its long side. */
CGImageRef bp_image(const uint8_t *data, size_t len, int most);
/* Draws `img` over w x h pixels as RGBA: cropped a little to fill, or whole on a plain ground. */
int bp_draw(CGImageRef img, uint32_t w, uint32_t h, uint8_t *rgba);
#endif
