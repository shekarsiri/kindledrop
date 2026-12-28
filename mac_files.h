/* Where KindleDrop keeps its own files on this Mac. Set KINDLEDROP_HOME to use another place. */
#ifndef MAC_FILES_H
#define MAC_FILES_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef enum {
    MF_DATA,    /* ~/Library/Application Support/KindleDrop: the last library, unfinished sends */
    MF_COVERS,  /* ~/Library/Caches/KindleDrop: covers and titles, safe to delete */
    MF_DELETED  /* ~/KindleDrop/Deleted Books: copies of books deleted from the Kindle */
} MfPlace;

/* Writes the path of `leaf` in `place`, making the folder. Returns 0 when it can't. */
int mf_path(MfPlace place, const char *leaf, char *out, size_t cap);
/* The same for a name not used yet: "Dune (2).epub". */
int mf_fresh_path(MfPlace place, const char *leaf, char *out, size_t cap);
/* The same in any folder that exists. */
int mf_fresh_in(const char *folder, const char *leaf, char *out, size_t cap);
/* The whole file, with a 0 after it, or NULL. Free it. */
uint8_t *mf_read(const char *path, size_t max, size_t *len);
/* Replaces a file in one step, so a crash never leaves half of one. */
int mf_write(const char *path, const void *data, size_t len);
#endif
