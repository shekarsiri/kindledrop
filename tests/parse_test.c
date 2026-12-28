/* Reads sample books, then thousands of damaged ones, which must never crash. */
#include "../book_parse.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint8_t *b; size_t n; } Mem;
static int mem_read(void *c, uint64_t at, uint32_t len, uint8_t *out) { Mem *m = c; if (at > m->n || len > m->n - at) return 0; memcpy(out, m->b + at, len); return 1; }
static int checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { failures++; printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)
static Mem load(const char *dir, const char *name) {
    char p[2000];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "rb");
    Mem m = {malloc(1u << 20), 0};
    if (f) { m.n = fread(m.b, 1, 1u << 20, f); fclose(f); }
    return m;
}
static BpBook look(const char *name, Mem *m) { BpBook b; BpSource s = {.size = m->n, .read = mem_read, .ctx = m}; bp_read(name, &s, &b); return b; }

/* A book the converter made: the title, the authors and the cover must be found in it. */
static int made(const char *dir, const char *name) {
    Mem m = load(dir, name);
    BpBook b = look(name, &m);
    CHECK(!strcmp(b.title, "Whole & “Únique”") && strstr(b.author, "Ann Author") && strstr(b.author, "Bo Writer") && b.cover);
    if (b.cover) CGImageRelease(b.cover);
    free(m.b);
    return failures != 0;
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    if (argc == 4 && !strcmp(argv[1], "made")) return made(argv[2], argv[3]);
    static const char *const NAMES[] = {"meta.epub", "page.epub", "book.azw3", "second.pdf", "blank.pdf"};
    Mem m[5];
    BpBook b[5];
    for (int i = 0; i < 5; i++) { m[i] = load(argv[1], NAMES[i]); b[i] = look(NAMES[i], &m[i]); }
    CHECK(!strcmp(b[0].title, "A Real Title") && !strcmp(b[0].author, "Daniel Larkin") && !strcmp(b[0].series, "Set") && b[0].number == 3 && b[0].cover);
    CHECK(!strcmp(b[1].title, "Only a Page") && !*b[1].author && b[1].cover && CGImageGetWidth(b[1].cover) == 200);
    CHECK(!strcmp(b[2].title, "Mobi Título") && !strcmp(b[2].author, "Jane Doe") && b[2].cover);
    CHECK(b[3].cover && !b[4].cover);
    for (int i = 0; i < 5; i++) if (b[i].cover) CGImageRelease(b[i].cover);
    /* Each run damages the books in the same way for the same seed. */
    srand((unsigned)atoi(argv[2]));
    int rounds = argc > 3 ? atoi(argv[3]) : 400;
    for (int r = 0; r < rounds; r++) for (int i = 0; i < 4; i++) {
        Mem bad = {malloc(m[i].n), m[i].n};
        memcpy(bad.b, m[i].b, m[i].n);
        if (r % 3 == 0) bad.n = (size_t)rand() % (m[i].n + 1);
        for (int k = r % 24; k-- && bad.n;) bad.b[(size_t)rand() % bad.n] = rand() % 4 ? (uint8_t)rand() : 0xFF;
        bad.b = realloc(bad.b, bad.n ? bad.n : 1); /* so reading past the end is caught */
        BpBook x = look(NAMES[i], &bad);
        if (x.cover) CGImageRelease(x.cover);
        free(bad.b);
    }
    for (int i = 0; i < 5; i++) free(m[i].b);
    printf("%d of %d checks passed, %d damaged books read\n", checks - failures, checks, rounds * 4);
    return failures != 0;
}
