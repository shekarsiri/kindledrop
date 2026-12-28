/* Fetches covers and titles from inside the books, in the background, and keeps them on the Mac.
 *
 * It only reads, and only the parts it needs. Between books it steps aside when another job
 * wants the Kindle. What it learned stays in ~/Library/Caches/KindleDrop, so each book is
 * looked at once. */
#include "book_parse.h"
#include "kindle_details.h"
#include "kindle_list.h"
#include "kindle_usb.h"
#include "mac_files.h"
#include <ImageIO/ImageIO.h>
#include <ctype.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define COVER_W 336
#define COVER_H 484
#define SAMPLE (64u << 10)
#define MAX_TRIES 2
#define DETAILS "details-1.txt" /* raise the number to look at every book again */

typedef struct { uint64_t key, print; uint32_t number; int cover; char *title, *author, *series; } Rec;
typedef struct { uint64_t key, size; uint32_t id; int twin; char *path; } Want;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER; /* guards the records and g_first */
static Rec *g_recs;
static uint32_t g_slots, g_used, g_loaded;
static uint64_t g_first[128];
static size_t g_first_n;

static Want *g_want;
static uint32_t g_want_n;
static atomic_int g_running, g_left, g_changes;
static uint64_t g_failed_key;
static int g_failed_times;

/* ---- What is known ---- */

static Rec *slot(uint64_t key) {
    if (!g_slots) return NULL;
    uint32_t i = (uint32_t)(key & (g_slots - 1));
    while (g_recs[i].key && g_recs[i].key != key) i = (i + 1) & (g_slots - 1);
    return &g_recs[i];
}
static Rec *known(uint64_t key) { Rec *r = slot(key); return r && r->key ? r : NULL; }

static void put(Rec r) {
    if (g_used * 2 >= g_slots) {
        uint32_t was = g_slots;
        Rec *old = g_recs, *grown = calloc(was ? was * 2 : 1024, sizeof *grown);
        if (!grown) return;
        g_recs = grown;
        g_slots = was ? was * 2 : 1024;
        for (uint32_t i = 0; i < was; i++) if (old[i].key) *slot(old[i].key) = old[i];
        free(old);
    }
    Rec *at = slot(r.key);
    if (!at->key) g_used++;
    else { free(at->title); free(at->author); free(at->series); }
    *at = r;
}

static void load(void) {
    char path[4096], *line;
    size_t len;
    if (g_loaded) return;
    g_loaded = 1;
    char *text = mf_path(MF_COVERS, DETAILS, path, sizeof path) ? (char *)mf_read(path, 64u << 20, &len) : NULL, *rest = text;
    while (text && (line = strsep(&rest, "\n"))) {
        char *f[7];
        int n = 0;
        while (n < 7 && (f[n] = strsep(&line, "\t"))) n++;
        if (n == 7) put((Rec){strtoull(f[0], NULL, 16), strtoull(f[3], NULL, 16), (uint32_t)strtoul(f[2], NULL, 10), *f[1] == '1', strdup(f[4]), strdup(f[5]), strdup(f[6])});
    }
    free(text);
    /* A book that made the app crash last time is not tried again. */
    if (mf_path(MF_COVERS, "trying.txt", path, sizeof path) && (text = (char *)mf_read(path, 64, &len))) {
        uint64_t key = strtoull(text, NULL, 16);
        if (key && !known(key)) put((Rec){.key = key, .print = 0, .title = strdup(""), .author = strdup(""), .series = strdup("")});
        free(text);
        unlink(path);
    }
}

static void save(const Rec *r) {
    char path[4096];
    FILE *f = mf_path(MF_COVERS, DETAILS, path, sizeof path) ? fopen(path, "a") : NULL;
    if (!f) return;
    fprintf(f, "%016" PRIx64 "\t%d\t%u\t%016" PRIx64 "\t%s\t%s\t%s\n", r->key, r->cover, r->number, r->print, r->title, r->author, r->series);
    fclose(f);
}

static int cover_path(uint64_t key, char *out, size_t cap) {
    char leaf[32];
    snprintf(leaf, sizeof leaf, "%016" PRIx64 ".jpg", key);
    return mf_path(MF_COVERS, leaf, out, cap);
}

/* ---- Looking inside one book ---- */

typedef struct { LIBMTP_mtpdevice_t *dev; uint32_t id; } Remote;
static int remote_read(void *ctx, uint64_t at, uint32_t len, uint8_t *out) { Remote *r = ctx; return ku_read(r->dev, r->id, at, len, out); }

static int save_cover(uint64_t key, CGImageRef img) {
    char path[4096];
    uint8_t *px = malloc(COVER_W * COVER_H * 4);
    int ok = 0;
    if (px && bp_draw(img, COVER_W, COVER_H, px) && cover_path(key, path, sizeof path)) {
        CGColorSpaceRef rgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CGContextRef c = CGBitmapContextCreate(px, COVER_W, COVER_H, 8, COVER_W * 4, rgb, (uint32_t)kCGImageAlphaNoneSkipLast);
        CGImageRef flat = c ? CGBitmapContextCreateImage(c) : NULL;
        CFMutableDataRef jpeg = CFDataCreateMutable(NULL, 0);
        CGImageDestinationRef to = flat ? CGImageDestinationCreateWithData(jpeg, CFSTR("public.jpeg"), 1, NULL) : NULL;
        if (to) {
            double q = 0.82;
            CFNumberRef n = CFNumberCreate(NULL, kCFNumberDoubleType, &q);
            const void *k[] = {kCGImageDestinationLossyCompressionQuality}, *v[] = {n};
            CFDictionaryRef o = CFDictionaryCreate(NULL, k, v, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
            CGImageDestinationAddImage(to, flat, o);
            ok = CGImageDestinationFinalize(to) && mf_write(path, CFDataGetBytePtr(jpeg), (size_t)CFDataGetLength(jpeg));
            CFRelease(o);
            CFRelease(n);
            CFRelease(to);
        }
        CFRelease(jpeg);
        if (flat) CGImageRelease(flat);
        if (c) CGContextRelease(c);
        CGColorSpaceRelease(rgb);
    }
    free(px);
    return ok;
}

/* The same number for files that are very likely the same: their start, middle and end. */
static uint64_t fingerprint(BpSource *s) {
    uint8_t *b = malloc(SAMPLE);
    uint64_t h = 1469598103934665603ull;
    uint32_t len = s->size < SAMPLE ? (uint32_t)s->size : SAMPLE;
    uint64_t at[3] = {0, (s->size - len) / 2, s->size - len};
    for (int i = 0; b && i < 3; i++) {
        if (!s->read(s->ctx, at[i], len, b)) { s->broken = 1; break; }
        for (uint32_t k = 0; k < len; k++) h = (h ^ b[k]) * 1099511628211ull;
    }
    free(b);
    return s->broken ? 0 : h ? h : 1;
}

/* The Kindle keeps covers of store books in system/thumbnails, named by the code that also ends
 * the book's own file name. */
typedef struct { char **name; uint32_t *id; uint64_t *size; uint32_t n; int listed; } Thumbs;

static void list_thumbs(LIBMTP_mtpdevice_t *dev, uint32_t storage, Thumbs *t) {
    if (t->listed) return;
    t->listed = 1;
    uint32_t folder = ku_folder(dev, storage, "system/thumbnails");
    LIBMTP_file_t *f = folder ? LIBMTP_Get_Files_And_Folders(dev, storage, folder) : NULL;
    while (f) {
        LIBMTP_file_t *next = f->next;
        char **names = realloc(t->name, (t->n + 1) * sizeof *names);
        if (names) t->name = names;
        uint32_t *ids = realloc(t->id, (t->n + 1) * sizeof *ids);
        if (ids) t->id = ids;
        uint64_t *sizes = realloc(t->size, (t->n + 1) * sizeof *sizes);
        if (sizes) t->size = sizes;
        if (names && ids && sizes && f->filename) { t->id[t->n] = f->item_id; t->size[t->n] = f->filesize; t->name[t->n++] = strdup(f->filename); }
        LIBMTP_destroy_file_t(f);
        f = next;
    }
    LIBMTP_Clear_Errorstack(dev);
}

static CGImageRef thumb_for(LIBMTP_mtpdevice_t *dev, uint32_t storage, Thumbs *t, const char *name) {
    char code[128];
    for (const char *p = name; *p;) {
        size_t n = 0, digits = 0;
        while (isupper((unsigned char)p[n]) || isdigit((unsigned char)p[n])) digits += isdigit((unsigned char)p[n++]) != 0;
        if (n >= 10 && n < sizeof code && digits) {
            memcpy(code, p, n);
            code[n] = 0;
            list_thumbs(dev, storage, t);
            for (uint32_t i = 0; i < t->n; i++) {
                if (!t->name[i] || !strstr(t->name[i], code) || !t->size[i] || t->size[i] > (8u << 20)) continue;
                uint8_t *b = malloc(t->size[i]);
                CGImageRef img = b && ku_read(dev, t->id[i], 0, (uint32_t)t->size[i], b) ? bp_image(b, t->size[i], 700) : NULL;
                free(b);
                if (img) return img;
            }
        }
        p += n ? n : 1;
    }
    return NULL;
}

/* Returns 0 when the Kindle stopped answering, so nothing is learned about this book. */
static int look(LIBMTP_mtpdevice_t *dev, uint32_t storage, const Want *w, Thumbs *thumbs) {
    char trying[4096], hex[20];
    uint32_t id = ku_file(dev, storage, w->path, w->size, w->id);
    if (!id) return 0;
    pthread_mutex_lock(&g_lock);
    Rec *old = known(w->key), r = {.key = w->key};
    int have = old != NULL;
    if (old) r = (Rec){w->key, 0, old->number, old->cover, strdup(old->title), strdup(old->author), strdup(old->series)};
    pthread_mutex_unlock(&g_lock);

    Remote remote = {dev, id};
    BpSource src = {.size = w->size, .read = remote_read, .ctx = &remote};
    if (!have) {
        BpBook b;
        snprintf(hex, sizeof hex, "%016" PRIx64, w->key);
        int marked = mf_path(MF_COVERS, "trying.txt", trying, sizeof trying) && mf_write(trying, hex, strlen(hex));
        bp_read(ku_name(w->path), &src, &b);
        if (!b.cover && !src.broken) b.cover = thumb_for(dev, storage, thumbs, ku_name(w->path));
        r.cover = b.cover && !src.broken && save_cover(w->key, b.cover);
        r.number = b.number;
        r.title = strdup(b.title);
        r.author = strdup(b.author);
        r.series = strdup(b.series);
        if (b.cover) CGImageRelease(b.cover);
        if (marked) unlink(trying);
    }
    if (w->twin && !src.broken) r.print = fingerprint(&src);
    if (src.broken || !r.title || !r.author || !r.series) { free(r.title); free(r.author); free(r.series); return 0; }
    pthread_mutex_lock(&g_lock);
    save(&r);
    put(r);
    pthread_mutex_unlock(&g_lock);
    atomic_fetch_add(&g_changes, 1);
    return 1;
}

/* ---- The background job ---- */

/* The next book: one on screen if there is any, else the first left. */
static Want *next_want(void) {
    Want *first = NULL;
    pthread_mutex_lock(&g_lock);
    for (size_t f = 0; f < g_first_n && !first; f++)
        for (uint32_t i = 0; i < g_want_n; i++) if (g_want[i].path && g_want[i].key == g_first[f]) { first = &g_want[i]; break; }
    pthread_mutex_unlock(&g_lock);
    for (uint32_t i = 0; i < g_want_n && !first; i++) if (g_want[i].path) first = &g_want[i];
    return first;
}

static void *worker(void *unused) {
    (void)unused;
    char why[320];
    Thumbs thumbs = {0};
    LIBMTP_mtpdevice_t *dev = ku_open(why, sizeof why);
    LIBMTP_devicestorage_t *st = dev ? ku_storage(dev) : NULL;
    Want *w;
    while (st && !ku_wanted() && (w = next_want())) {
        if (!look(dev, st->id, w, &thumbs)) {
            g_failed_times = g_failed_key == w->key ? g_failed_times + 1 : 1;
            g_failed_key = w->key;
            if (g_failed_times < MAX_TRIES) break; /* perhaps unplugged: look again later */
            pthread_mutex_lock(&g_lock); /* this one book can't be read; not saved, so the next start tries again */
            put((Rec){.key = w->key, .print = 1, .title = strdup(""), .author = strdup(""), .series = strdup("")});
            pthread_mutex_unlock(&g_lock);
        }
        free(w->path);
        w->path = NULL;
        atomic_fetch_sub(&g_left, 1);
    }
    for (uint32_t i = 0; i < thumbs.n; i++) free(thumbs.name[i]);
    free(thumbs.name); free(thumbs.id); free(thumbs.size);
    if (dev) LIBMTP_Release_Device(dev);
    atomic_store(&g_running, 0);
    ku_give_back();
    return NULL;
}

static int by_size(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

/* Starts looking at every listed book not looked at yet, newest first. Returns how many are
 * left, or 0 when there is nothing to do or the Kindle is in use. */
uint32_t kc_start(void) {
    KlList *l = kl_now();
    if (!l->count || atomic_load(&g_running) || !ku_take_if_idle()) return 0;
    for (uint32_t i = 0; i < g_want_n; i++) free(g_want[i].path);
    free(g_want);
    g_want_n = 0;
    g_want = calloc(l->count, sizeof *g_want);
    uint64_t *sizes = malloc(l->count * sizeof *sizes);
    if (g_want && sizes) {
        for (uint32_t i = 0; i < l->count; i++) sizes[i] = l->books[i].size;
        qsort(sizes, l->count, sizeof *sizes, by_size);
        pthread_mutex_lock(&g_lock);
        load();
        for (uint32_t i = 0; i < l->count; i++) {
            const KlBook *b = &l->books[i];
            uint64_t key = kl_key(b), *at = bsearch(&b->size, sizes, l->count, sizeof *sizes, by_size);
            int twin = at && b->size && ((at > sizes && at[-1] == b->size) || (at + 1 < sizes + l->count && at[1] == b->size));
            Rec *r = known(key);
            char *path = !r || (twin && !r->print) ? strdup(b->path) : NULL;
            if (path) g_want[g_want_n++] = (Want){key, b->size, b->id, twin, path};
        }
        pthread_mutex_unlock(&g_lock);
    }
    free(sizes);
    uint32_t n = g_want_n;
    pthread_t t;
    atomic_store(&g_left, (int)n);
    atomic_store(&g_running, 1);
    if (!n || pthread_create(&t, NULL, worker, NULL)) {
        atomic_store(&g_running, 0);
        ku_give_back();
        return 0;
    }
    pthread_detach(t);
    return n;
}

uint32_t kc_running(void) { return (uint32_t)atomic_load(&g_running); }
uint32_t kc_left(void) { int n = atomic_load(&g_left); return n > 0 ? (uint32_t)n : 0; }
/* Goes up each time something was learned. */
uint32_t kc_changes(void) { return (uint32_t)atomic_load(&g_changes); }

/* The book on screen to look at before others; key 0 starts a new list of them. */
void kc_first(uint64_t key) {
    pthread_mutex_lock(&g_lock);
    if (!key) g_first_n = 0;
    else if (g_first_n < sizeof g_first / sizeof *g_first) g_first[g_first_n++] = key;
    pthread_mutex_unlock(&g_lock);
}

/* What is known about a book. which: 0 title, 1 author, 2 series. */
uint64_t kc_text(uint64_t key, uint32_t which, uint8_t *out, size_t cap) {
    pthread_mutex_lock(&g_lock);
    load();
    Rec *r = known(key);
    const char *s = !r ? "" : which == 0 ? r->title : which == 1 ? r->author : r->series;
    size_t n = strlen(s);
    if (out && cap) memcpy(out, s, n < cap ? n : cap);
    pthread_mutex_unlock(&g_lock);
    return n;
}
/* which: 0 whether a cover is saved, 1 number in its series, 2 fingerprint. */
uint64_t kc_number(uint64_t key, uint32_t which) {
    pthread_mutex_lock(&g_lock);
    load();
    Rec *r = known(key);
    uint64_t n = !r ? 0 : which == 0 ? (uint64_t)r->cover : which == 1 ? r->number : r->print;
    pthread_mutex_unlock(&g_lock);
    return n;
}

/* Draws a saved cover over w x h pixels as RGBA. Returns 0 when there is none. */
uint32_t kc_pixels(uint64_t key, uint32_t w, uint32_t h, uint8_t *out, size_t cap) {
    char path[4096];
    size_t len;
    if ((uint64_t)w * h * 4 > cap || !cover_path(key, path, sizeof path)) return 0;
    uint8_t *b = mf_read(path, 8u << 20, &len);
    CGImageRef img = b ? bp_image(b, len, (int)(h > w ? h : w)) : NULL;
    free(b);
    uint32_t ok = img && bp_draw(img, w, h, out);
    if (img) CGImageRelease(img);
    return ok;
}

static char *one_line(const char *s) {
    char *own = strdup(s);
    for (char *p = own; p && *p; p++) if (*p == '\t' || *p == '\n' || *p == '\r') *p = ' ';
    return own;
}

/* A moved book keeps its cover, and the author and series its old folders told. */
void kc_carry(uint64_t from, uint64_t to, const char *title, const char *author, const char *series, uint32_t number) {
    char was[4096], now[4096];
    pthread_mutex_lock(&g_lock);
    load();
    Rec *old = known(from);
    if (old && from != to) {
        int cover = old->cover && cover_path(from, was, sizeof was) && cover_path(to, now, sizeof now) && !rename(was, now);
        Rec r = {to, old->print, number, cover, one_line(title), one_line(author), one_line(series)};
        if (r.title && r.author && r.series) { save(&r); put(r); }
        else { free(r.title); free(r.author); free(r.series); }
    }
    pthread_mutex_unlock(&g_lock);
}

/* A book made from another one starts with that one's cover and titles, so it needs no look inside. */
uint32_t kc_like(uint64_t from, uint64_t to) {
    char was[4096], now[4096];
    uint32_t done = 0;
    pthread_mutex_lock(&g_lock);
    load();
    Rec *old = known(from);
    if (old && old->cover && *old->title && from != to && !known(to) && cover_path(from, was, sizeof was) && cover_path(to, now, sizeof now)) {
        size_t len;
        uint8_t *b = mf_read(was, 8u << 20, &len);
        if (b && mf_write(now, b, len)) {
            Rec r = {to, 0, old->number, 1, strdup(old->title), strdup(old->author), strdup(old->series)};
            if (r.title && r.author && r.series) { save(&r); put(r); done = 1; }
            else { free(r.title); free(r.author); free(r.series); }
        }
        free(b);
    }
    pthread_mutex_unlock(&g_lock);
    return done;
}
