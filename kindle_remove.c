/* Saves copies of books on the Mac, and deletes books from the Kindle.
 *
 * kr_delete() deletes a book only after a copy of it is on the Mac and every byte was compared.
 * This is the only file that removes anything. Others call kr_remove(): kindle_sender.c for an
 * incomplete copy of its own, kindle_move.c for the original of a compared copy, and
 * kindle_extras.c for a copy that is the same, byte for byte, as one that stays. */
#include "kindle_remove.h"
#include "kindle_list.h"
#include "kindle_usb.h"
#include "mac_deleted.h"
#include "mac_files.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { KR_IDLE = 0, KR_COPYING = 1, KR_CHECKING = 2, KR_DELETING = 3, KR_DONE = 4, KR_FAILED = 5 };

static atomic_int g_state = KR_IDLE;
static atomic_ullong g_got;
static int g_delete;
static uint32_t g_id;
static uint64_t g_size, g_key;
static char g_path[4096], g_to[4096], g_error[320], g_title[1024], g_author[1024];

static void say(const char *s) { snprintf(g_error, sizeof g_error, "%s", s); }

int kr_remove(LIBMTP_mtpdevice_t *dev, uint32_t storage, const char *path, uint64_t size, uint32_t id) {
    if (!id || ku_file(dev, storage, path, size, id) != id) return 0;
    if (LIBMTP_Delete_Object(dev, id)) { LIBMTP_Clear_Errorstack(dev); return 0; }
    LIBMTP_file_t *left = LIBMTP_Get_Filemetadata(dev, id);
    LIBMTP_Clear_Errorstack(dev);
    if (!left) return 1;
    LIBMTP_destroy_file_t(left);
    return 0;
}

int kr_is_start_of(LIBMTP_mtpdevice_t *dev, uint32_t id, uint64_t size, int fd) {
    if (!size) return 1;
    KuCompare c = {fd, 0, 0};
    return !LIBMTP_Get_File_To_Handler(dev, id, ku_compare_chunk, &c, NULL, NULL) && !c.differs && c.at == size;
}

static int on_progress(uint64_t const got, uint64_t const total, void const *const data) {
    (void)total; (void)data;
    atomic_store(&g_got, got);
    return 0;
}

/* Copies to a new file next to the final one, checks it, then gives it its name. */
static int copy_to_mac(LIBMTP_mtpdevice_t *dev, uint32_t id) {
    char part[4200];
    if ((size_t)snprintf(part, sizeof part, "%s.kindledrop-part", g_to) >= sizeof part) { say("The place to save it has too long a name."); return 0; }
    int fd = open(part, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) { say("Couldn’t save there. Choose another folder."); return 0; }
    struct stat st;
    int ok = 0;
    if (LIBMTP_Get_File_To_File_Descriptor(dev, id, fd, on_progress, NULL)) say("Copying stopped part way. Your book is still on the Kindle.");
    else if (atomic_store(&g_state, KR_CHECKING), fstat(fd, &st) || (uint64_t)st.st_size != g_size || fsync(fd) || !kr_is_start_of(dev, id, g_size, fd))
        say("The copy didn’t match your book, so it was thrown away. Your book is still on the Kindle.");
    else if (rename(part, g_to)) say("Couldn’t save there. Choose another folder.");
    else ok = 1;
    close(fd);
    if (!ok) unlink(part);
    return ok;
}

static int run(void) {
    if (g_delete && !mf_fresh_path(MF_DELETED, ku_name(g_path), g_to, sizeof g_to)) { say("Couldn’t make the Deleted Books folder on this Mac."); return KR_FAILED; }
    LIBMTP_mtpdevice_t *dev = ku_open(g_error, sizeof g_error);
    if (!dev) return KR_FAILED;
    int result = KR_FAILED;
    LIBMTP_devicestorage_t *st = ku_storage(dev);
    uint32_t id = st ? ku_file(dev, st->id, g_path, g_size, g_id) : 0;
    if (!st) say("The Kindle stopped answering. Unlock it and try again.");
    else if (!id) say("This book isn’t where it was on the Kindle. Read the Kindle again, then retry.");
    else if (copy_to_mac(dev, id)) {
        if (!g_delete) result = KR_DONE;
        else {
            atomic_store(&g_state, KR_DELETING);
            /* Before it goes, so that a copy never lacks where it came from. */
            mb_note(g_to, g_path, g_size, g_key, g_title, g_author);
            if (kr_remove(dev, st->id, g_path, g_size, id)) result = KR_DONE;
            else say("The Kindle didn’t delete this book. A copy is in Deleted Books on this Mac.");
        }
    }
    LIBMTP_Release_Device(dev);
    return result;
}

static void *worker(void *unused) {
    (void)unused;
    int result = run();
    atomic_store(&g_state, result);
    ku_give_back();
    return NULL;
}

static void keep_text(char *out, size_t cap, const uint8_t *in, size_t len) {
    if (len >= cap || (len && memchr(in, 0, len))) len = 0;
    if (len) memcpy(out, in, len);
    out[len] = 0;
}

static int start(const uint8_t *path, size_t len, uint64_t size, const uint8_t *to, size_t to_len, int delete, const uint8_t *title, size_t title_len, const uint8_t *author, size_t author_len) {
    if (!ku_take()) return 0;
    keep_text(g_title, sizeof g_title, title, title_len);
    keep_text(g_author, sizeof g_author, author, author_len);
    g_error[0] = 0;
    atomic_store(&g_got, 0);
    int bad = !len || len >= sizeof g_path || memchr(path, 0, len) || to_len >= sizeof g_to || (to_len && memchr(to, 0, to_len));
    if (!bad) {
        memcpy(g_path, path, len);
        g_path[len] = 0;
        if (to_len) memcpy(g_to, to, to_len);
        g_to[to_len] = 0;
        g_size = size;
        g_delete = delete;
        g_id = 0;
        g_key = 0;
        KlList *l = kl_now();
        for (uint32_t i = 0; i < l->count; i++) if (l->books[i].size == size && !strcmp(l->books[i].path, g_path)) { g_id = l->books[i].id; g_key = kl_key(&l->books[i]); }
        /* Deleting is only for books: never the Kindle's own files. */
        bad = !ku_is_book(ku_name(g_path)) || (!delete && !to_len);
    }
    pthread_t t;
    if (!bad) { atomic_store(&g_state, KR_COPYING); bad = pthread_create(&t, NULL, worker, NULL); }
    if (bad) {
        say("Could not start.");
        atomic_store(&g_state, KR_FAILED);
        ku_give_back();
        return 1;
    }
    pthread_detach(t);
    return 1;
}

/* Copies a book to the file `to` on the Mac. Returns 0, changing nothing, while the Kindle is in use. */
uint32_t kr_save(const uint8_t *path, size_t len, uint64_t size, const uint8_t *to, size_t to_len) { return (uint32_t)start(path, len, size, to, to_len, 0, NULL, 0, NULL, 0); }
/* Copies a book to Deleted Books on the Mac, checks the copy, then deletes it from the Kindle.
 * The title and author are noted for the list of deleted books. */
uint32_t kr_delete(const uint8_t *path, size_t len, uint64_t size, const uint8_t *title, size_t title_len, const uint8_t *author, size_t author_len) {
    return (uint32_t)start(path, len, size, NULL, 0, 1, title, title_len, author, author_len);
}

uint32_t kr_state(void) { return (uint32_t)atomic_load(&g_state); }
uint64_t kr_got(void) { return atomic_load(&g_got); }
static int busy(void) { int s = atomic_load(&g_state); return s == KR_COPYING || s == KR_CHECKING || s == KR_DELETING; }

/* After KR_DONE: takes a deleted book off the list. Call once, from the window's thread. */
uint32_t kr_adopt(void) {
    int done = KR_DONE;
    if (!atomic_compare_exchange_strong(&g_state, &done, KR_IDLE)) return 0;
    if (g_delete) kl_deleted(g_path, g_size);
    return 1;
}

/* 0: where the copy is on the Mac. 1: why it failed. */
uint64_t kr_text(uint32_t which, uint8_t *out, size_t cap) {
    if (busy()) return 0;
    const char *s = which ? g_error : g_to;
    size_t n = strlen(s);
    if (out && cap) memcpy(out, s, n < cap ? n : cap);
    return n;
}
