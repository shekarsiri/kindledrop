#include "kindle_list.h"
#include "mac_files.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_SAVED (64u << 20)
static KlList g_list;
KlList *kl_now(void) { return &g_list; }

int kl_add(KlList *l, const char *path, uint64_t size, uint64_t added, uint32_t id) {
    if (l->count == l->cap) {
        uint32_t cap = l->cap ? l->cap * 2 : 256;
        KlBook *grown = realloc(l->books, cap * sizeof *grown);
        if (!grown) return 0;
        l->books = grown;
        l->cap = cap;
    }
    char *own = strdup(path);
    if (!own) return 0;
    l->books[l->count++] = (KlBook){own, size, added, id};
    return 1;
}

void kl_clear(KlList *l) {
    for (uint32_t i = 0; i < l->count; i++) free(l->books[i].path);
    free(l->books);
    free(l->calibre);
    memset(l, 0, sizeof *l);
}

uint64_t kl_key(const KlBook *b) {
    char tail[64];
    uint64_t h = 1469598103934665603ull;
    snprintf(tail, sizeof tail, "|%" PRIu64 "|%" PRIu64, b->size, b->added);
    for (const char *p = b->path; *p; p++) h = (h ^ (uint8_t)*p) * 1099511628211ull;
    for (const char *p = tail; *p; p++) h = (h ^ (uint8_t)*p) * 1099511628211ull;
    return h ? h : 1;
}

/* One line for the Kindle, then one for each book. */
static void save(int with_calibre) {
    char path[4096], *text = NULL;
    size_t len = 0;
    FILE *f = open_memstream(&text, &len);
    if (!f) return;
    fprintf(f, "KindleDrop 1\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%s\n", g_list.total, g_list.free, g_list.read_at, g_list.model);
    for (uint32_t i = 0; i < g_list.count; i++) {
        KlBook *b = &g_list.books[i];
        if (!strpbrk(b->path, "\n\r")) fprintf(f, "%" PRIu64 "\t%" PRIu64 "\t%u\t%s\n", b->size, b->added, b->id, b->path);
    }
    fclose(f);
    if (mf_path(MF_DATA, "library.txt", path, sizeof path)) mf_write(path, text, len);
    free(text);
    if (with_calibre && mf_path(MF_DATA, "calibre.json", path, sizeof path)) mf_write(path, g_list.calibre ? (void *)g_list.calibre : "", g_list.calibre_len);
}

void kl_adopt(KlList *next) {
    kl_clear(&g_list);
    g_list = *next;
    memset(next, 0, sizeof *next);
    save(1);
}

void kl_sent(const char *path, uint64_t size, uint64_t added, uint32_t id) {
    /* It can be listed already, when what was left of an earlier try is finished. */
    for (uint32_t i = 0; i < g_list.count; i++) if (!strcmp(g_list.books[i].path, path)) { g_list.books[i] = (KlBook){g_list.books[i].path, size, added, id}; save(0); return; }
    if (!kl_add(&g_list, path, size, added, id)) return;
    g_list.free -= g_list.free > size ? size : g_list.free;
    save(0);
}

void kl_deleted(const char *path, uint64_t size) {
    for (uint32_t i = 0; i < g_list.count; i++) {
        if (g_list.books[i].size != size || strcmp(g_list.books[i].path, path)) continue;
        free(g_list.books[i].path);
        memmove(&g_list.books[i], &g_list.books[i + 1], (--g_list.count - i) * sizeof *g_list.books);
        g_list.free += size;
        save(0);
        return;
    }
}

/* Loads the list saved last time. Returns 0, changing nothing, when there is none. */
uint32_t kl_load(void) {
    char path[4096];
    size_t len = 0;
    if (!mf_path(MF_DATA, "library.txt", path, sizeof path)) return 0;
    char *text = (char *)mf_read(path, MAX_SAVED, &len), *rest = text, *line;
    if (!text) return 0;
    KlList l = {0};
    int at = 0, ok = (line = strsep(&rest, "\n")) && sscanf(line, "KindleDrop 1\t%" SCNu64 "\t%" SCNu64 "\t%" SCNu64 "\t%n", &l.total, &l.free, &l.read_at, &at) == 3 && at;
    if (ok) snprintf(l.model, sizeof l.model, "%s", line + at);
    while (ok && (line = strsep(&rest, "\n"))) {
        uint64_t size, added;
        uint32_t id;
        at = 0;
        if (sscanf(line, "%" SCNu64 "\t%" SCNu64 "\t%u\t%n", &size, &added, &id, &at) == 3 && at && line[at]) ok = kl_add(&l, line + at, size, added, id);
    }
    free(text);
    if (!ok || !l.count) { kl_clear(&l); return 0; }
    if (mf_path(MF_DATA, "calibre.json", path, sizeof path)) l.calibre = mf_read(path, MAX_SAVED, &l.calibre_len);
    kl_clear(&g_list);
    g_list = l;
    return 1;
}
