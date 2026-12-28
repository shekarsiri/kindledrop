/* Whether a book was read or written on, on the Kindle. Only reads. */
#ifndef KINDLE_TRACES_H
#define KINDLE_TRACES_H
#include <libmtp.h>
#include <stdint.h>

enum { KT_UNKNOWN = -1, KT_NONE = 0, KT_PLACE = 1, KT_NOTES = 2 };

/* KT_NOTES when there is handwriting for the book `id` at `path`, KT_PLACE when the Kindle keeps
 * anything else a reader leaves, such as a reading place or highlights. KT_UNKNOWN when the
 * Kindle doesn't answer. Remembers each folder it listed until kt_forget(). */
int kt_look(LIBMTP_mtpdevice_t *dev, uint32_t storage, const char *path, uint32_t id);
void kt_forget(void);
#endif
