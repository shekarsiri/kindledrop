/* Removes extra copies of a book: files that hold exactly what another file on the Kindle holds.
 *
 * It reads the copy that stays to a file on the Mac, compares every byte of each extra copy with
 * that file, and only then removes the extra one with kr_remove(). Nothing is saved on the Mac.
 * An extra copy stays when it differs, or when it was read or written on. Just before each removal
 * it asks the Kindle again that the copy that stays is still there, and is another file. */
#include "kindle_list.h"
#include "kindle_remove.h"
#include "kindle_traces.h"
#include "kindle_usb.h"
#include "mac_files.h"
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

enum { KE_IDLE = 0, KE_WORKING = 1, KE_DONE = 2, KE_FAILED = 3 };
#define MAX_EXTRAS 64
#define MAX_PAIRS 2000

typedef struct { char path[4096]; uint32_t id; int removed; } Extra;
static atomic_int g_state = KE_IDLE;
static atomic_ullong g_got;
static char g_keep[4096], g_error[320];
static uint32_t g_keep_id, g_count, g_differ, g_read;
static uint64_t g_size, g_before;
static int g_retry, g_first;
static Extra g_extras[MAX_EXTRAS];

static void say(const char *s) { snprintf(g_error, sizeof g_error, "%s", s); }

static int on_progress(uint64_t const got, uint64_t const total, void const *const data) {
    (void)total; (void)data;
    atomic_store(&g_got, g_before + got);
    return 0;
}

/* different.txt has one line for each pair found to differ: the copy that stayed, the other, their size. */
static void note_differs(const char *other) {
    char file[4096], add[8300], *line, *out = NULL;
    size_t len = 0;
    if (strpbrk(g_keep, "\t\n") || strpbrk(other, "\t\n") || !mf_path(MF_DATA, "different.txt", file, sizeof file)) return;
    snprintf(add, sizeof add, "%s\t%s\t%" PRIu64, g_keep, other, g_size);
    char *text = (char *)mf_read(file, 4u << 20, &len), *rest = text;
    FILE *f = open_memstream(&out, &len);
    if (f) {
        fprintf(f, "%s\n", add);
        for (int kept = 0; text && kept < MAX_PAIRS && (line = strsep(&rest, "\n"));) if (*line && strcmp(line, add)) { fprintf(f, "%s\n", line); kept++; }
        if (!fclose(f)) mf_write(file, out, len);
    }
    free(out);
    free(text);
}

/* The pairs that were compared and differ, one line each. */
uint64_t ke_pairs(uint8_t *out, size_t cap) {
    char file[4096];
    size_t len = 0;
    uint8_t *text = mf_path(MF_DATA, "different.txt", file, sizeof file) ? mf_read(file, 4u << 20, &len) : NULL;
    if (!text) return 0;
    if (out && cap) memcpy(out, text, len < cap ? len : cap);
    free(text);
    return len;
}

static int clean_open(LIBMTP_mtpdevice_t *dev, int fd) {
    say("The Kindle stopped answering. No copy was removed that wasn’t compared.");
    LIBMTP_devicestorage_t *st = ku_storage(dev);
    if (!st) return KE_FAILED;
    if (g_first) kt_forget();
    uint32_t keep = ku_file(dev, st->id, g_keep, g_size, g_keep_id);
    if (!keep) { say("The copy to keep isn’t where it was. Read the Kindle again, then retry."); g_retry = 0; return KE_FAILED; }
    for (uint32_t i = 0; i < g_count; i++) {
        Extra *e = &g_extras[i];
        e->id = ku_file(dev, st->id, e->path, g_size, e->id);
        if (!e->id) { say("An extra copy isn’t where it was. Read the Kindle again, then retry."); g_retry = 0; return KE_FAILED; }
        int twice = e->id == keep;
        for (uint32_t k = 0; k < i; k++) twice |= g_extras[k].id == e->id;
        if (twice) { say("The Kindle lists one file twice, so nothing was removed."); g_retry = 0; return KE_FAILED; }
    }
    struct stat now;
    if (LIBMTP_Get_File_To_File_Descriptor(dev, keep, fd, on_progress, NULL) || fstat(fd, &now) || (uint64_t)now.st_size != g_size) return KE_FAILED;
    for (uint32_t i = 0; i < g_count; i++) {
        Extra *e = &g_extras[i];
        g_before = g_size * (i + 1);
        int level = kt_look(dev, st->id, e->path, e->id);
        if (level == KT_UNKNOWN) return KE_FAILED;
        if (level != KT_NONE) { g_read++; continue; }
        int same = ku_same(dev, e->id, g_size, fd, on_progress);
        if (same < 0) return KE_FAILED;
        if (!same) { g_differ++; note_differs(e->path); continue; }
        if (ku_file(dev, st->id, g_keep, g_size, keep) != keep) return KE_FAILED;
        if (!kr_remove(dev, st->id, e->path, g_size, e->id)) { say("The Kindle didn’t remove an extra copy."); return KE_FAILED; }
        e->removed = 1;
    }
    atomic_store(&g_got, g_size * (g_count + 1));
    return KE_DONE;
}

static void *worker(void *unused) {
    (void)unused;
    char temp[4096];
    int result = KE_FAILED, fd = mf_path(MF_DATA, "comparing.tmp", temp, sizeof temp) ? open(temp, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600) : -1;
    if (fd < 0) say("Couldn’t save a working copy on this Mac, so nothing was removed.");
    else {
        LIBMTP_mtpdevice_t *dev = ku_open(g_error, sizeof g_error);
        if (dev) {
            result = clean_open(dev, fd);
            LIBMTP_Release_Device(dev);
        }
        close(fd);
        unlink(temp);
    }
    atomic_store(&g_state, result);
    ku_give_back();
    return NULL;
}

static uint32_t listed_id(const char *path) {
    KlList *l = kl_now();
    for (uint32_t i = 0; i < l->count; i++) if (l->books[i].size == g_size && !strcmp(l->books[i].path, path)) return l->books[i].id;
    return 0;
}

static int in_documents(const char *path) { return !strncasecmp(path, "documents/", 10); }

/* Keeps the book at `keep` and removes its copies, one path on each line, all of `size` bytes.
 * `first` is 1 for the first book of a run. Returns 0, changing nothing, while the Kindle is in use. */
uint32_t ke_start(const uint8_t *keep, size_t len, uint64_t size, const uint8_t *extras, size_t extras_len, uint32_t first) {
    if (!ku_take()) return 0;
    g_error[0] = 0;
    g_retry = 1;
    g_first = first != 0;
    g_size = size;
    g_count = g_differ = g_read = 0;
    g_before = 0;
    atomic_store(&g_got, 0);
    int ok = size && len && len < sizeof g_keep && extras_len && !memchr(keep, 0, len) && !memchr(extras, 0, extras_len);
    if (ok) {
        memcpy(g_keep, keep, len);
        g_keep[len] = 0;
        g_keep_id = listed_id(g_keep);
        ok = ku_is_book(ku_name(g_keep));
    }
    char *text = ok ? strndup((const char *)extras, extras_len) : NULL, *rest = text, *line;
    ok = ok && text;
    while (ok && (line = strsep(&rest, "\n"))) {
        /* Only books, never the copy that stays, and never the only copy the Kindle shows. */
        ok = g_count < MAX_EXTRAS && strlen(line) < sizeof g_extras->path && ku_is_book(ku_name(line)) && strcasecmp(line, g_keep) && (in_documents(g_keep) || !in_documents(line));
        for (uint32_t i = 0; ok && i < g_count; i++) ok = strcasecmp(g_extras[i].path, line) != 0;
        if (!ok) break;
        Extra *e = &g_extras[g_count++];
        snprintf(e->path, sizeof e->path, "%s", line);
        e->id = listed_id(line);
        e->removed = 0;
    }
    free(text);
    pthread_t t;
    if (ok) { atomic_store(&g_state, KE_WORKING); ok = !pthread_create(&t, NULL, worker, NULL); }
    if (ok) { pthread_detach(t); return 1; }
    say("These copies can’t be cleaned up.");
    g_retry = 0;
    g_count = 0;
    atomic_store(&g_state, KE_FAILED);
    ku_give_back();
    return 1;
}

uint32_t ke_state(void) { return (uint32_t)atomic_load(&g_state); }
/* Bytes read and compared: the size once for the copy that stays, and once for each extra one. */
uint64_t ke_got(void) { return atomic_load(&g_got); }
uint32_t ke_can_retry(void) { return (uint32_t)g_retry; }

/* When done or failed: takes the removed copies off the list, once. Returns how many. Call from
 * the window's thread. */
uint32_t ke_adopt(void) {
    int s = atomic_load(&g_state);
    if (s != KE_DONE && s != KE_FAILED) return 0;
    uint32_t n = 0;
    for (uint32_t i = 0; i < g_count; i++) if (g_extras[i].removed) { kl_deleted(g_extras[i].path, g_size); g_extras[i].removed = 0; n++; }
    return n;
}

/* How many copies stay because they differ (0), or because they were read (1). */
uint32_t ke_stay(uint32_t which) { return which ? g_read : g_differ; }

/* Why it failed. */
uint64_t ke_error(uint8_t *out, size_t cap) {
    if (atomic_load(&g_state) != KE_FAILED) return 0;
    size_t n = strlen(g_error);
    if (out && cap) memcpy(out, g_error, n < cap ? n : cap);
    return n;
}
