/* The only code that makes folders on the Kindle. */
#ifndef KINDLE_MOVE_H
#define KINDLE_MOVE_H
#include <libmtp.h>
#include <stdint.h>

/* The id of the folder at `path`, which is "documents" or inside it, making every missing folder
 * on the way. 0 when it can't, or when a name can't be used on a Kindle. */
uint32_t km_folder(LIBMTP_mtpdevice_t *dev, uint32_t storage, const char *path);
#endif
