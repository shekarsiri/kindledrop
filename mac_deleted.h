/* The books in Deleted Books on this Mac, and where on the Kindle each came from. */
#ifndef MAC_DELETED_H
#define MAC_DELETED_H
#include <stdint.h>

/* Notes that the Mac's file `copy` is the book that was at `path` on the Kindle. `key` finds its cover. */
int mb_note(const char *copy, const char *path, uint64_t size, uint64_t key, const char *title, const char *author);
#endif
