/* The books last seen on the Kindle, kept on the Mac so the window opens at once.
 * Only the window's thread uses this list; the reader hands over a finished one. */
#ifndef KINDLE_LIST_H
#define KINDLE_LIST_H
#include <stddef.h>
#include <stdint.h>

/* `path` starts at the top of the Kindle: "documents/Downloads/Dune.epub". `id` is only a hint. */
typedef struct { char *path; uint64_t size, added; uint32_t id; } KlBook;
typedef struct {
    KlBook *books; uint32_t count, cap;
    uint8_t *calibre; size_t calibre_len;
    uint64_t total, free, read_at;
    char model[128];
} KlList;

int kl_add(KlList *l, const char *path, uint64_t size, uint64_t added, uint32_t id);
void kl_clear(KlList *l);
KlList *kl_now(void);
/* Makes `next` the list, empties `next`, and saves it. */
void kl_adopt(KlList *next);
/* Adds or removes one book after it was sent or deleted, and saves. */
void kl_sent(const char *path, uint64_t size, uint64_t added, uint32_t id);
void kl_deleted(const char *path, uint64_t size);
/* Names a book's saved cover and titles: changes when the file on the Kindle is replaced. */
uint64_t kl_key(const KlBook *b);
#endif
