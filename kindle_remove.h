/* The only code that removes anything from the Kindle. */
#ifndef KINDLE_REMOVE_H
#define KINDLE_REMOVE_H
#include <libmtp.h>
#include <stdint.h>

/* Removes the one file at exactly `path` with exactly `size` bytes, after asking the Kindle again
 * that `id` still is that file. Never removes a folder. Returns 1 when it is gone. */
int kr_remove(LIBMTP_mtpdevice_t *dev, uint32_t storage, const char *path, uint64_t size, uint32_t id);
/* 1 when the first `size` bytes of the Mac's open file are exactly the Kindle's file. */
int kr_is_start_of(LIBMTP_mtpdevice_t *dev, uint32_t id, uint64_t size, int fd);
#endif
