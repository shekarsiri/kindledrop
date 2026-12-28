#include "kindle_usb.h"
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

/* libmtp marks the Scribe with these two; both make the Kindle drop off USB. */
#define FLAG_UNLOAD_DRIVER 0x00000002u
#define FLAG_FORCE_RESET_ON_CLOSE 0x10000000u
#define AMAZON_VENDOR_ID 0x1949
#define READ_PIECE (512u << 10)
#define MAX_PARENTS 24

static atomic_int g_taken, g_wanted;
static pthread_once_t g_once = PTHREAD_ONCE_INIT;

int ku_take_if_idle(void) { int free_now = 0; return atomic_compare_exchange_strong(&g_taken, &free_now, 1); }
int ku_take(void) {
    int took = ku_take_if_idle();
    atomic_store(&g_wanted, !took);
    return took;
}
int ku_wanted(void) { return atomic_load(&g_wanted); }
void ku_give_back(void) { atomic_store(&g_taken, 0); }

static const char *const BOOK_EXT[] = {"epub", "mobi", "azw", "azw3", "pdf", "txt", "cbz", "cbr", "kfx", "prc", "doc", "docx"};

int ku_is_book(const char *name) {
    const char *dot = strrchr(name, '.');
    if (name[0] == '.' || !dot) return 0;
    for (size_t i = 0; i < sizeof BOOK_EXT / sizeof *BOOK_EXT; i++)
        if (!strcasecmp(dot + 1, BOOK_EXT[i])) return 1;
    return 0;
}

const char *ku_name(const char *path) { const char *slash = strrchr(path, '/'); return slash ? slash + 1 : path; }

uint32_t ku_plugged(void) {
    CFMutableDictionaryRef want = IOServiceMatching("IOUSBHostDevice");
    if (!want) return 0;
    int vendor = AMAZON_VENDOR_ID;
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberIntType, &vendor);
    CFDictionarySetValue(want, CFSTR("idVendor"), n);
    CFDictionarySetValue(want, CFSTR("idProduct"), CFSTR("*"));
    CFRelease(n);
    io_service_t s = IOServiceGetMatchingService(kIOMainPortDefault, want); /* releases want */
    if (!s) return 0;
    IOObjectRelease(s);
    return 1;
}

LIBMTP_mtpdevice_t *ku_open(char *why, size_t cap) {
    pthread_once(&g_once, LIBMTP_Init);
    LIBMTP_raw_device_t *raw = NULL;
    LIBMTP_mtpdevice_t *dev = NULL;
    int n = 0;
    if (LIBMTP_Detect_Raw_Devices(&raw, &n) != LIBMTP_ERROR_NONE || n <= 0) {
        snprintf(why, cap, "No Kindle found. Plug it in, then unlock its screen.");
        free(raw);
        return NULL;
    }
    snprintf(why, cap, "No Kindle found among the connected devices.");
    for (int i = 0; i < n; i++) {
        if (raw[i].device_entry.vendor_id != AMAZON_VENDOR_ID) continue;
        raw[i].device_entry.device_flags &= ~(FLAG_UNLOAD_DRIVER | FLAG_FORCE_RESET_ON_CLOSE);
        dev = LIBMTP_Open_Raw_Device_Uncached(&raw[i]);
        if (!dev) snprintf(why, cap, "It’s plugged in but not answering. Wake it, enter your passcode, and close any other app that uses it.");
        break;
    }
    free(raw);
    return dev;
}

LIBMTP_devicestorage_t *ku_storage(LIBMTP_mtpdevice_t *dev) {
    if (LIBMTP_Get_Storage(dev, LIBMTP_STORAGE_SORTBY_NOTSORTED) != 0 || !dev->storage) return NULL;
    LIBMTP_devicestorage_t *best = dev->storage;
    for (LIBMTP_devicestorage_t *s = best->next; s; s = s->next)
        if (s->MaxCapacity > best->MaxCapacity) best = s;
    return best;
}

/* The id of the entry `name` directly in `parent`. Folder names match in any case; a file must
 * match exactly, size included. */
static uint32_t entry_in(LIBMTP_mtpdevice_t *dev, uint32_t storage, uint32_t parent, const char *name, size_t len, int folder, uint64_t size) {
    uint32_t id = 0;
    LIBMTP_file_t *f = LIBMTP_Get_Files_And_Folders(dev, storage, parent);
    while (f) {
        LIBMTP_file_t *next = f->next;
        int is_folder = f->filetype == LIBMTP_FILETYPE_FOLDER;
        if (f->filename && is_folder == folder && strlen(f->filename) == len
            && (folder ? !strncasecmp(f->filename, name, len) : (!memcmp(f->filename, name, len) && f->filesize == size))) id = f->item_id;
        LIBMTP_destroy_file_t(f);
        f = next;
    }
    return id;
}

static uint32_t folder_at(LIBMTP_mtpdevice_t *dev, uint32_t storage, const char *path, size_t len) {
    uint32_t at = LIBMTP_FILES_AND_FOLDERS_ROOT;
    const char *end = path + len;
    while (path < end) {
        const char *slash = memchr(path, '/', (size_t)(end - path));
        size_t part = (size_t)((slash ? slash : end) - path);
        if (!part || !(at = entry_in(dev, storage, at, path, part, 1, 0))) return 0;
        path += part + (slash != NULL);
    }
    return at;
}

uint32_t ku_folder(LIBMTP_mtpdevice_t *dev, uint32_t storage, const char *path) {
    return *path ? folder_at(dev, storage, path, strlen(path)) : 0;
}

/* True when the Kindle says right now that `id` is the file at `path` with `size` bytes. */
static int hint_holds(LIBMTP_mtpdevice_t *dev, const char *path, uint64_t size, uint32_t id) {
    size_t len = strlen(path);
    int depth = 0, ok = 0;
    while (id && id != LIBMTP_FILES_AND_FOLDERS_ROOT && depth < MAX_PARENTS) {
        LIBMTP_file_t *f = LIBMTP_Get_Filemetadata(dev, id);
        if (!f) break;
        size_t start = len;
        while (start && path[start - 1] != '/') start--;
        int folder = f->filetype == LIBMTP_FILETYPE_FOLDER;
        int same = f->filename && strlen(f->filename) == len - start && !memcmp(f->filename, path + start, len - start)
            && folder == (depth > 0) && (depth > 0 || f->filesize == size);
        uint32_t parent = f->parent_id;
        LIBMTP_destroy_file_t(f);
        if (!same) break;
        if (!start) { ok = parent == 0 || parent == LIBMTP_FILES_AND_FOLDERS_ROOT; break; }
        len = start - 1;
        id = parent;
        depth++;
    }
    LIBMTP_Clear_Errorstack(dev);
    return ok;
}

uint32_t ku_file(LIBMTP_mtpdevice_t *dev, uint32_t storage, const char *path, uint64_t size, uint32_t hint) {
    if (hint && hint_holds(dev, path, size, hint)) return hint;
    const char *name = ku_name(path);
    uint32_t folder = name == path ? LIBMTP_FILES_AND_FOLDERS_ROOT : folder_at(dev, storage, path, (size_t)(name - path - 1));
    return folder ? entry_in(dev, storage, folder, name, strlen(name), 0, size) : 0;
}

int ku_read(LIBMTP_mtpdevice_t *dev, uint32_t id, uint64_t at, uint32_t len, uint8_t *out) {
    while (len) {
        unsigned char *got = NULL;
        unsigned int n = 0;
        int bad = LIBMTP_GetPartialObject(dev, id, at, len < READ_PIECE ? len : READ_PIECE, &got, &n);
        if (bad || !got || !n || n > len) { free(got); LIBMTP_Clear_Errorstack(dev); return 0; }
        memcpy(out, got, n);
        free(got);
        out += n; at += n; len -= n;
    }
    return 1;
}

uint16_t ku_compare_chunk(void *params, void *priv, uint32_t len, unsigned char *data, uint32_t *took) {
    (void)params;
    KuCompare *c = priv;
    uint8_t mine[16384];
    for (uint32_t done = 0; done < len && !c->differs;) {
        size_t want = len - done < sizeof mine ? len - done : sizeof mine;
        ssize_t n = pread(c->fd, mine, want, (off_t)(c->at + done));
        if (n <= 0 || memcmp(mine, data + done, (size_t)n)) c->differs = 1;
        else done += (uint32_t)n;
    }
    c->at += len;
    *took = len;
    return LIBMTP_HANDLER_RETURN_OK;
}

int ku_same(LIBMTP_mtpdevice_t *dev, uint32_t id, uint64_t size, int fd, LIBMTP_progressfunc_t progress) {
    KuCompare c = {fd, 0, 0};
    if (LIBMTP_Get_File_To_Handler(dev, id, ku_compare_chunk, &c, progress, NULL)) { LIBMTP_Clear_Errorstack(dev); return -1; }
    return !c.differs && c.at == size;
}
