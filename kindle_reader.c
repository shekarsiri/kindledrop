/* Reads which books are on the Kindle. This file only reads.
 *
 * kd_start() reads on a background thread, then releases the Kindle. When kd_state() turns
 * KD_READY, kd_adopt() makes the result the current list. A read that fails changes nothing. */
#include "kindle_list.h"
#include "kindle_usb.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

enum { KD_IDLE = 0, KD_LOADING = 1, KD_READY = 2, KD_FAILED = 3 };
enum { KD_TEXT_PATH = 0, KD_TEXT_MODEL = 1, KD_TEXT_ERROR = 2 };
#define MAX_DEPTH 16
#define MAX_CALIBRE (64u << 20)

static atomic_int g_state = KD_IDLE;
static KlList g_next; /* the reader's until KD_READY, then the window's */
static uint32_t g_ms;
static char g_error[256];

/* The Kindle's own folders. Everything else outside "documents" was put there by someone. */
static const char *const SKIP_DIR[] = {"dictionaries"};
static const char *const SKIP_TOP[] = {"system", "audible", "voice", "screenshots", "fonts", "extensions"};

static int in(const char *name, const char *const *list, size_t n) {
    for (size_t i = 0; i < n; i++) if (!strcasecmp(name, list[i])) return 1;
    return 0;
}

static int skip_dir(const char *name, int depth) {
    size_t n = strlen(name);
    return name[0] == '.' || (n >= 4 && !strcasecmp(name + n - 4, ".sdr")) || in(name, SKIP_DIR, sizeof SKIP_DIR / sizeof *SKIP_DIR)
        || (depth == 0 && in(name, SKIP_TOP, sizeof SKIP_TOP / sizeof *SKIP_TOP));
}

static char *join(const char *dir, const char *name) {
    size_t n = strlen(dir) + strlen(name) + 2;
    char *out = malloc(n);
    if (out) snprintf(out, n, "%s%s%s", dir, *dir ? "/" : "", name);
    return out;
}

typedef struct { uint32_t id; uint64_t size; int documents; } Top;

/* Returns 0 when the Kindle stops answering, so a partial list is never shown as complete. */
static int walk(LIBMTP_mtpdevice_t *dev, uint32_t storage, uint32_t folder, const char *rel, int depth, Top *top) {
    LIBMTP_Clear_Errorstack(dev);
    LIBMTP_file_t *f = LIBMTP_Get_Files_And_Folders(dev, storage, folder);
    int ok = f || !LIBMTP_Get_Errorstack(dev);
    while (f) {
        LIBMTP_file_t *next = f->next;
        if (ok && f->filename) {
            int dir = f->filetype == LIBMTP_FILETYPE_FOLDER;
            if (depth == 0 && dir && !strcasecmp(f->filename, "documents")) top->documents = 1;
            if (depth == 0 && !dir && !strcmp(f->filename, "metadata.calibre")) { top->id = f->item_id; top->size = f->filesize; }
            if (dir ? (!skip_dir(f->filename, depth) && depth < MAX_DEPTH) : ku_is_book(f->filename)) {
                char *path = join(rel, f->filename);
                if (!path) ok = 0;
                else if (dir) ok = walk(dev, storage, f->item_id, path, depth + 1, top);
                else ok = kl_add(&g_next, path, f->filesize, f->modificationdate > 0 ? (uint64_t)f->modificationdate : 0, f->item_id);
                free(path);
            }
        }
        LIBMTP_destroy_file_t(f);
        f = next;
    }
    return ok;
}

/* Calibre leaves metadata.calibre at the top of a Kindle it has used. It only improves titles,
 * so any problem here just means going without it. */
static void read_calibre(LIBMTP_mtpdevice_t *dev, const Top *top) {
    if (!top->id || !top->size || top->size > MAX_CALIBRE) return;
    FILE *tmp = tmpfile();
    if (!tmp) return;
    uint8_t *buf = malloc(top->size);
    if (buf && LIBMTP_Get_File_To_File_Descriptor(dev, top->id, fileno(tmp), NULL, NULL) == 0) {
        size_t got = 0;
        while (got < top->size) {
            ssize_t n = pread(fileno(tmp), buf + got, top->size - got, (off_t)got);
            if (n <= 0) break;
            got += (size_t)n;
        }
        if (got == top->size) { g_next.calibre = buf; g_next.calibre_len = got; buf = NULL; }
    }
    free(buf);
    fclose(tmp);
    LIBMTP_Clear_Errorstack(dev);
}

static int read_library(void) {
    LIBMTP_mtpdevice_t *dev = ku_open(g_error, sizeof g_error);
    if (!dev) return 0;
    int ok = 0;
    char *model = LIBMTP_Get_Modelname(dev);
    snprintf(g_next.model, sizeof g_next.model, "%s", model ? model : "Kindle");
    free(model);
    snprintf(g_error, sizeof g_error, "The Kindle stopped answering. Unlock its screen and try again.");
    LIBMTP_devicestorage_t *st = ku_storage(dev);
    if (st) {
        Top top = {0};
        g_next.total = st->MaxCapacity;
        g_next.free = st->FreeSpaceInBytes;
        ok = walk(dev, st->id, LIBMTP_FILES_AND_FOLDERS_ROOT, "", 0, &top) && top.documents;
        if (ok) read_calibre(dev, &top);
        g_next.read_at = (uint64_t)time(NULL);
    }
    LIBMTP_Release_Device(dev);
    return ok;
}

static void *worker(void *unused) {
    (void)unused;
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    int ok = read_library();
    clock_gettime(CLOCK_MONOTONIC, &b);
    g_ms = (uint32_t)((b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000);
    if (ok) g_error[0] = 0;
    /* Publish before letting go, or a new read could start and be marked finished by this one. */
    atomic_store(&g_state, ok ? KD_READY : KD_FAILED);
    ku_give_back();
    return NULL;
}

/* Starts a read. Returns 0, changing nothing, while another job is using the Kindle. */
uint32_t kd_start(void) {
    if (!ku_take()) return 0;
    atomic_store(&g_state, KD_LOADING);
    kl_clear(&g_next);
    g_ms = 0;
    g_error[0] = 0;
    pthread_t t;
    if (pthread_create(&t, NULL, worker, NULL)) {
        snprintf(g_error, sizeof g_error, "Could not start reading the Kindle.");
        atomic_store(&g_state, KD_FAILED);
        ku_give_back();
        return 1;
    }
    pthread_detach(t);
    return 1;
}

uint32_t kd_state(void) { return (uint32_t)atomic_load(&g_state); }

/* Makes a finished read the current list, once. */
uint32_t kd_adopt(void) {
    int ready = KD_READY;
    if (!atomic_compare_exchange_strong(&g_state, &ready, KD_IDLE)) return 0;
    kl_adopt(&g_next);
    return 1;
}

static int settled(void) { return atomic_load(&g_state) != KD_LOADING; }
static const KlBook *book(uint32_t i) { return i < kl_now()->count ? &kl_now()->books[i] : NULL; }

static uint32_t day_of(time_t t) {
    struct tm d;
    if (t <= 0 || !localtime_r(&t, &d)) return 0;
    return (uint32_t)((d.tm_year + 1900) * 10000 + (d.tm_mon + 1) * 100 + d.tm_mday);
}

uint32_t kd_millis(void) { return settled() ? g_ms : 0; }
uint32_t kd_count(void) { return kl_now()->count; }
uint64_t kd_total(void) { return kl_now()->total; }
uint64_t kd_free(void) { return kl_now()->free; }
uint64_t kd_size(uint32_t i) { return book(i) ? book(i)->size : 0; }
uint64_t kd_key(uint32_t i) { return book(i) ? kl_key(book(i)) : 0; }
/* When the book was added: seconds since 1970, and the local day as 20261228. 0 when unknown. */
uint64_t kd_added(uint32_t i) { return book(i) ? book(i)->added : 0; }
uint32_t kd_day(uint32_t i) { return book(i) ? day_of((time_t)book(i)->added) : 0; }
uint32_t kd_today(void) { return day_of(time(NULL)); }
/* When the list was read: the local day, and the time as 1421 for 14:21. */
uint32_t kd_read_day(void) { return day_of((time_t)kl_now()->read_at); }
uint32_t kd_read_time(void) {
    time_t t = (time_t)kl_now()->read_at;
    struct tm d;
    return localtime_r(&t, &d) ? (uint32_t)(d.tm_hour * 100 + d.tm_min) : 0;
}

static uint64_t copy_out(const void *s, size_t n, uint8_t *out, size_t cap) {
    if (out && cap && s) memcpy(out, s, n < cap ? n : cap);
    return n;
}

/* These copy into out and return the full length in bytes; longer than cap means cut short. */
uint64_t kd_text(uint32_t which, uint32_t i, uint8_t *out, size_t cap) {
    const char *s = which == KD_TEXT_PATH ? (book(i) ? book(i)->path : "") : which == KD_TEXT_MODEL ? kl_now()->model : settled() ? g_error : "";
    return copy_out(s, strlen(s), out, cap);
}
uint64_t kd_calibre(uint8_t *out, size_t cap) { return copy_out(kl_now()->calibre, kl_now()->calibre_len, out, cap); }
