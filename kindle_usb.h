/* What every file that talks to the Kindle shares: opening it, the one lock on it, and finding
 * things on it. Nothing here changes the Kindle. */
#ifndef KINDLE_USB_H
#define KINDLE_USB_H
#include <libmtp.h>
#include <stddef.h>
#include <stdint.h>

/* Only one job may use the Kindle at a time. ku_take() returns 1 when taken; when it can't, it
 * asks the job in the background (covers) to step aside, which ku_wanted() tells that job. */
int ku_take(void);
int ku_take_if_idle(void);
int ku_wanted(void);
void ku_give_back(void);

/* 1 while a Kindle is on USB, locked or not. Quick, and never opens it. */
uint32_t ku_plugged(void);

/* Opens the Kindle, or returns NULL and says why in `why`. */
LIBMTP_mtpdevice_t *ku_open(char *why, size_t cap);
/* The largest storage, or NULL when the Kindle is locked. */
LIBMTP_devicestorage_t *ku_storage(LIBMTP_mtpdevice_t *dev);
/* The id of the folder at `path` ("documents/Downloads", any case), or 0. */
uint32_t ku_folder(LIBMTP_mtpdevice_t *dev, uint32_t storage, const char *path);
/* The id of the file at exactly `path` with exactly `size` bytes, or 0. `hint` is an id seen
 * earlier: it only saves time, and is checked against the Kindle before it is believed. */
uint32_t ku_file(LIBMTP_mtpdevice_t *dev, uint32_t storage, const char *path, uint64_t size, uint32_t hint);
/* Reads `len` bytes at `at` without fetching the whole file. Returns 1 when all were read. */
int ku_read(LIBMTP_mtpdevice_t *dev, uint32_t id, uint64_t at, uint32_t len, uint8_t *out);

int ku_is_book(const char *name);
/* The part after the last "/". */
const char *ku_name(const char *path);

/* For comparing the Kindle's copy of a file with an open file on the Mac, in one pass. */
typedef struct { int fd; uint64_t at; int differs; } KuCompare;
uint16_t ku_compare_chunk(void *params, void *compare, uint32_t len, unsigned char *data, uint32_t *took);
/* 1 when the Kindle's file `id` holds exactly the `size` bytes of the Mac's file, 0 when it
 * differs, -1 when it can't be read. */
int ku_same(LIBMTP_mtpdevice_t *dev, uint32_t id, uint64_t size, int fd, LIBMTP_progressfunc_t progress);
#endif
