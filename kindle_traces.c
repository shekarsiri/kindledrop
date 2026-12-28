/* Finds out which books were read or written on, so the right copy of a book is kept.
 *
 * Next to "Dune.epub" the Kindle makes the folder "Dune.sdr". That alone means nothing: it often
 * holds only the Kindle's own version of the book. Files in it count as reading, except those with
 * the endings in NOT_READING. For a book sent by USB they can also be deeper, next to the Kindle's
 * version: "Dune.sdr/ID!!PDOC/book.sdr/book….yjr"; there, only the endings in READING count.
 * Handwriting is elsewhere: ".notebooks/ID!!PDOC!!notebook",
 * where ID is also in a name inside "Dune.sdr", or in the book's own name. */
#include "kindle_traces.h"
#include "kindle_list.h"
#include "kindle_usb.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum { IDLE = 0, RUNNING = 1, DONE = 2, STOPPED = 3, ASIDE = 4 };
#define MIN_ID 16

/* What comes with a book from the shop, or is made without reading. */
static const char *const NOT_READING[] = {"meta", "mf", "voucher", "asc", "kll", "kllc", "han", "phl", "previewdata", "lpu", "kfx", "azw", "azw6", "azw.md", "md", "res", "db", "apnx", "failed"};

/* Last page read, and highlights and notes, for each kind of book. */
static const char *const READING[] = {"yjf", "yjr", "azw3f", "azw3r", "mbp1", "mbp", "mbs", "pds", "pdt", "pobi", "tas", "tan"};
#define DEPTH 3 /* folders in a ".sdr" folder that are looked in */

typedef struct { char *name; uint32_t id; } Entry;
typedef struct { uint32_t folder; Entry *sdr; uint32_t n; } Shelf;
/* These belong to whoever has the Kindle, see ku_take(). */
static Shelf *g_shelves;
static uint32_t g_shelf_count;
static Entry g_pens[2048];
static uint32_t g_pen_count;
static int g_pens_read;

typedef struct { char *path; uint64_t size; uint32_t id; int level; } Want;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static Want *g_wants, *g_known; /* g_known is behind g_lock */
static uint32_t g_want_count, g_known_count;
static atomic_int g_state = IDLE;
static int g_aside; /* the worker's: it stopped because something else needs the Kindle */

void kt_forget(void) {
    for (uint32_t i = 0; i < g_shelf_count; i++) {
        for (uint32_t k = 0; k < g_shelves[i].n; k++) free(g_shelves[i].sdr[k].name);
        free(g_shelves[i].sdr);
    }
    free(g_shelves);
    g_shelves = NULL;
    g_shelf_count = 0;
    while (g_pen_count) free(g_pens[--g_pen_count].name);
    g_pens_read = 0;
}

static LIBMTP_file_t *list(LIBMTP_mtpdevice_t *dev, uint32_t storage, uint32_t folder, int *ok) {
    LIBMTP_Clear_Errorstack(dev);
    LIBMTP_file_t *f = LIBMTP_Get_Files_And_Folders(dev, storage, folder);
    *ok = f || !LIBMTP_Get_Errorstack(dev);
    LIBMTP_Clear_Errorstack(dev);
    return f;
}

static LIBMTP_file_t *next_of(LIBMTP_file_t *f) { LIBMTP_file_t *next = f->next; LIBMTP_destroy_file_t(f); return next; }

static int ends_with(const char *name, const char *end) {
    size_t n = strlen(name), e = strlen(end);
    return n > e && !strcasecmp(name + n - e, end);
}

/* The IDs of everything written on. */
static int read_pens(LIBMTP_mtpdevice_t *dev, uint32_t storage) {
    if (g_pens_read) return 1;
    int ok;
    uint32_t folder = 0;
    for (LIBMTP_file_t *f = list(dev, storage, LIBMTP_FILES_AND_FOLDERS_ROOT, &ok); f; f = next_of(f))
        if (f->filename && f->filetype == LIBMTP_FILETYPE_FOLDER && !strcmp(f->filename, ".notebooks")) folder = f->item_id;
    if (!ok) return 0;
    if (folder) {
        for (LIBMTP_file_t *f = list(dev, storage, folder, &ok); f; f = next_of(f)) {
            char *end = f->filename ? strstr(f->filename, "!!") : NULL;
            if (!end || end - f->filename < MIN_ID) continue;
            if (g_pen_count == sizeof g_pens / sizeof *g_pens || !(g_pens[g_pen_count].name = strndup(f->filename, (size_t)(end - f->filename)))) ok = 0;
            else g_pen_count++;
        }
        if (!ok) return 0;
    }
    g_pens_read = 1;
    return 1;
}

static int has_pen(const char *name) {
    for (uint32_t i = 0; i < g_pen_count; i++) if (strcasestr(name, g_pens[i].name)) return 1;
    return 0;
}

/* The ".sdr" folders in `folder`, listed once. */
static Shelf *shelf(LIBMTP_mtpdevice_t *dev, uint32_t storage, uint32_t folder) {
    for (uint32_t i = 0; i < g_shelf_count; i++) if (g_shelves[i].folder == folder) return &g_shelves[i];
    Shelf s = {.folder = folder};
    int ok;
    for (LIBMTP_file_t *f = list(dev, storage, folder, &ok); f; f = next_of(f)) {
        if (!ok || !f->filename || f->filetype != LIBMTP_FILETYPE_FOLDER || !ends_with(f->filename, ".sdr")) continue;
        Entry *grown = realloc(s.sdr, (s.n + 1) * sizeof *grown);
        if (grown) s.sdr = grown;
        char *name = grown ? strndup(f->filename, strlen(f->filename) - 4) : NULL;
        if (name) s.sdr[s.n++] = (Entry){name, f->item_id};
        else ok = 0;
    }
    Shelf *grown = ok ? realloc(g_shelves, (g_shelf_count + 1) * sizeof *grown) : NULL;
    if (!grown) {
        while (s.n) free(s.sdr[--s.n].name);
        free(s.sdr);
        return NULL;
    }
    g_shelves = grown;
    g_shelves[g_shelf_count] = s;
    return &g_shelves[g_shelf_count++];
}

static int is_reading(const char *name) {
    const char *dot = strrchr(name, '.');
    for (size_t i = 0; dot && i < sizeof NOT_READING / sizeof *NOT_READING; i++) if (!strcasecmp(dot + 1, NOT_READING[i])) return 0;
    return 1;
}

/* "book.yjr", and also "book.yjr.bad_file", which the Kindle set aside. */
static int is_kept_reading(const char *name) {
    const char *dot = strrchr(name, '.');
    size_t len = dot && !strcasecmp(dot, ".bad_file") ? (size_t)(dot - name) : strlen(name);
    for (size_t i = 0; i < sizeof READING / sizeof *READING; i++) {
        size_t e = strlen(READING[i]);
        if (len > e + 1 && name[len - e - 1] == '.' && !strncasecmp(name + len - e, READING[i], e)) return 1;
    }
    return 0;
}

/* What a folder in a ".sdr" folder tells. */
static int look_in(LIBMTP_mtpdevice_t *dev, uint32_t storage, uint32_t folder, int depth) {
    int ok, level = KT_NONE;
    uint32_t inner[32], n = 0;
    for (LIBMTP_file_t *f = list(dev, storage, folder, &ok); f; f = next_of(f)) {
        if (!f->filename) continue;
        if (f->filetype != LIBMTP_FILETYPE_FOLDER) { if (is_kept_reading(f->filename)) level = KT_PLACE; }
        else if (!strcasecmp(f->filename, "res") || !strcasecmp(f->filename, "attachables")) continue;
        else if (n < sizeof inner / sizeof *inner) inner[n++] = f->item_id;
        else ok = 0;
    }
    if (!ok) return KT_UNKNOWN;
    for (uint32_t i = 0; level == KT_NONE && depth > 1 && i < n; i++) level = look_in(dev, storage, inner[i], depth - 1);
    return level;
}

int kt_look(LIBMTP_mtpdevice_t *dev, uint32_t storage, const char *path, uint32_t id) {
    if (!read_pens(dev, storage)) return KT_UNKNOWN;
    const char *name = ku_name(path), *dot = strrchr(name, '.');
    size_t stem = dot ? (size_t)(dot - name) : strlen(name);
    if (has_pen(name)) return KT_NOTES;
    LIBMTP_file_t *f = LIBMTP_Get_Filemetadata(dev, id);
    LIBMTP_Clear_Errorstack(dev);
    if (!f) return KT_UNKNOWN;
    uint32_t parent = f->parent_id ? f->parent_id : LIBMTP_FILES_AND_FOLDERS_ROOT;
    LIBMTP_destroy_file_t(f);
    Shelf *s = shelf(dev, storage, parent);
    if (!s) return KT_UNKNOWN;
    int level = KT_NONE;
    for (uint32_t i = 0; i < s->n; i++) {
        if (strlen(s->sdr[i].name) != stem || strncasecmp(s->sdr[i].name, name, stem)) continue;
        int ok;
        uint32_t inner[32], n = 0;
        for (f = list(dev, storage, s->sdr[i].id, &ok); f; f = next_of(f)) {
            if (!f->filename) continue;
            if (f->filetype == LIBMTP_FILETYPE_FOLDER) { if (n < sizeof inner / sizeof *inner) inner[n++] = f->item_id; else ok = 0; }
            if (has_pen(f->filename)) level = KT_NOTES;
            else if (level < KT_PLACE && f->filetype != LIBMTP_FILETYPE_FOLDER && is_reading(f->filename)) level = KT_PLACE;
        }
        if (!ok) return KT_UNKNOWN;
        for (uint32_t k = 0; level == KT_NONE && k < n; k++) level = look_in(dev, storage, inner[k], DEPTH);
        if (level == KT_UNKNOWN) return KT_UNKNOWN;
    }
    return level;
}

static void drop(Want *w, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) free(w[i].path);
    free(w);
}

static int run(void) {
    char why[300];
    LIBMTP_mtpdevice_t *dev = ku_open(why, sizeof why);
    if (!dev) return 0;
    LIBMTP_devicestorage_t *st = ku_storage(dev);
    int ok = st != NULL;
    kt_forget();
    for (uint32_t i = 0; ok && i < g_want_count; i++) {
        Want *w = &g_wants[i];
        if (ku_wanted()) { ok = 0; break; }
        uint32_t id = ku_file(dev, st->id, w->path, w->size, w->id);
        /* A book that is gone was not read; a Kindle that is gone doesn't know "documents" either. */
        w->level = id ? kt_look(dev, st->id, w->path, id) : ku_folder(dev, st->id, "documents") ? KT_NONE : KT_UNKNOWN;
        ok = w->level != KT_UNKNOWN;
    }
    kt_forget();
    LIBMTP_Release_Device(dev);
    g_aside = !ok && ku_wanted();
    return ok;
}

static void *worker(void *unused) {
    (void)unused;
    g_aside = 0;
    int ok = run();
    if (ok) {
        pthread_mutex_lock(&g_lock);
        drop(g_known, g_known_count);
        g_known = g_wants;
        g_known_count = g_want_count;
        pthread_mutex_unlock(&g_lock);
    } else drop(g_wants, g_want_count);
    g_wants = NULL;
    g_want_count = 0;
    atomic_store(&g_state, ok ? DONE : g_aside ? ASIDE : STOPPED);
    ku_give_back();
    return NULL;
}

/* Looks at these books, one path on each line. Steps aside for any other job. Returns 0, changing
 * nothing, while the Kindle is in use. */
uint32_t kt_start(const uint8_t *paths, size_t len) {
    if (!ku_take_if_idle()) return 0;
    char *text = len ? strndup((const char *)paths, len) : strdup(""), *rest = text, *line;
    KlList *l = kl_now();
    int ok = text != NULL;
    g_wants = ok ? calloc(l->count + 1, sizeof *g_wants) : NULL;
    g_want_count = 0;
    ok = g_wants != NULL;
    while (ok && (line = strsep(&rest, "\n"))) {
        for (uint32_t i = 0; ok && *line && i < l->count; i++) {
            if (strcmp(l->books[i].path, line)) continue;
            if (g_want_count < l->count) g_wants[g_want_count++] = (Want){strdup(line), l->books[i].size, l->books[i].id, KT_UNKNOWN};
            ok = g_wants[g_want_count - 1].path != NULL;
            break;
        }
    }
    free(text);
    pthread_t t;
    atomic_store(&g_state, RUNNING);
    if (ok && !pthread_create(&t, NULL, worker, NULL)) { pthread_detach(t); return 1; }
    if (g_wants) drop(g_wants, g_want_count);
    g_wants = NULL;
    g_want_count = 0;
    atomic_store(&g_state, STOPPED);
    ku_give_back();
    return 1;
}

/* 1 looking, 2 done, 3 failed before the end, 4 stepped aside for another job. */
uint32_t kt_state(void) { return (uint32_t)atomic_load(&g_state); }

/* What was found for a book: 0 nothing, or not looked at; 1 reading; 2 handwriting. */
uint32_t kt_level(const uint8_t *path, size_t len) {
    uint32_t level = 0;
    pthread_mutex_lock(&g_lock);
    for (uint32_t i = 0; i < g_known_count; i++)
        if (strlen(g_known[i].path) == len && !memcmp(g_known[i].path, path, len)) { level = (uint32_t)g_known[i].level; break; }
    pthread_mutex_unlock(&g_lock);
    return level;
}
