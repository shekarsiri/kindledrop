/* Runs the reader, save/delete and covers against a pretend Kindle. Run with tests/run.sh. */
#include "fake_kindle.h"
#include <sys/stat.h>

uint32_t kd_start(void), kd_state(void), kd_adopt(void), kd_count(void), kl_load(void);
uint32_t kr_save(const uint8_t *, size_t, uint64_t, const uint8_t *, size_t), kr_delete(const uint8_t *, size_t, uint64_t, const uint8_t *, size_t, const uint8_t *, size_t), kr_state(void), kr_adopt(void);
uint64_t kr_text(uint32_t, uint8_t *, size_t);
uint32_t kc_start(void), kc_running(void), kc_left(void), kc_pixels(uint64_t, uint32_t, uint32_t, uint8_t *, size_t);
uint64_t kc_text(uint64_t, uint32_t, uint8_t *, size_t), kc_number(uint64_t, uint32_t);
enum { READY = 2, READ_FAILED = 3, SAVED = 4, FAILED = 5 };

static const char *text(uint32_t which) { static char e[4200]; e[kr_text(which, (uint8_t *)e, sizeof e - 1)] = 0; return e; }
#define CHECK(x) do { checks++; if (!(x)) { failures++; printf("FAILED line %d: %s (state %u, \"%s\")\n", __LINE__, #x, kr_state(), text(1)); } } while (0)

static void wait_free(void) { while (!ku_take()) usleep(2000); ku_give_back(); }
static uint32_t read_all(void) { kd_start(); wait_free(); return kd_state(); }
static int listed(const char *path) { for (uint32_t i = 0; i < kl_now()->count; i++) if (!strcmp(kl_now()->books[i].path, path)) return 1; return 0; }
static uint32_t delete(const char *path, uint64_t size) { kr_delete((const uint8_t *)path, strlen(path), size, (const uint8_t *)"A\tTitle", 7, (const uint8_t *)"Ann", 3); wait_free(); return kr_state(); }
uint64_t mb_list(uint8_t *, size_t), mb_fresh(const uint8_t *, size_t, const uint8_t *, size_t, uint8_t *, size_t), mb_repair_place(const uint8_t *, size_t, uint8_t *, size_t);
uint32_t mb_repair_done(const uint8_t *, size_t), mb_clock(uint64_t, uint32_t), bp_ready(const uint8_t *, size_t);
static const char *deleted(void) { static char b[4000]; b[mb_list((uint8_t *)b, sizeof b - 1)] = 0; return b; }
static uint32_t save_to(const char *path, uint64_t size, const char *to) { kr_save((const uint8_t *)path, strlen(path), size, (const uint8_t *)to, strlen(to)); wait_free(); return kr_state(); }
static int file_is(const char *path, const char *want) {
    char b[200] = {0};
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t n = fread(b, 1, sizeof b - 1, f);
    fclose(f);
    return n == strlen(want) && !memcmp(b, want, n);
}

int main(int argc, char **argv) {
    if (!start_tests()) return 2;
    reset();
    add(10, LIBMTP_FILES_AND_FOLDERS_ROOT, 0, "Top.pdf", "top");
    add(11, LIBMTP_FILES_AND_FOLDERS_ROOT, 1, "Kids", NULL);
    add(12, 11, 1, "Deep", NULL);
    add(13, 12, 0, "Tale.epub", "tale");
    add(14, LIBMTP_FILES_AND_FOLDERS_ROOT, 1, "system", NULL);
    add(15, 14, 0, "secret.txt", "x");
    add(16, 2, 1, "Old Book.sdr", NULL);
    add(17, 16, 0, "notes.txt", "notes");
    add(18, LIBMTP_FILES_AND_FOLDERS_ROOT, 0, "metadata.calibre", "[]");
    CHECK(kl_load() == 0);
    CHECK(read_all() == READY && kd_count() == 0 && kd_adopt() == 1 && kd_adopt() == 0);
    CHECK(kd_count() == 4 && listed("Top.pdf") && listed("Kids/Deep/Tale.epub") && listed("documents/Downloads/Old Book.epub") && kl_now()->calibre_len == 2);
    /* A failed read keeps the list, and the list survives a restart. */
    locked = 1; CHECK(read_all() == READ_FAILED && kd_adopt() == 0 && kd_count() == 4); locked = 0;
    list_error = 1; CHECK(read_all() == READ_FAILED && kd_count() == 4); list_error = 0;
    CHECK(kl_load() == 1 && kd_count() == 4 && listed("Kids/Deep/Tale.epub") && kl_now()->calibre_len == 2 && !strcmp(kl_now()->model, "Kindle Test"));

    /* Finding a file again: a right hint is quick, a wrong one is never believed. */
    listings = 0; CHECK(ku_file(&device, 9, "documents/Downloads/Old Book.epub", 11, 3) == 3 && listings == 0);
    CHECK(ku_file(&device, 9, "documents/Downloads/Old Book.epub", 11, 4) == 3 && listings > 0);
    CHECK(ku_file(&device, 9, "documents/Downloads/Old Book.epub", 12, 3) == 0);
    CHECK(ku_file(&device, 9, "Kids/Old Book.epub", 11, 3) == 0 && ku_file(&device, 9, "documents/Downloads", 0, 2) == 0);
    CHECK(ku_file(&device, 9, "Top.pdf", 3, 10) == 10 && ku_file(&device, 9, "Top.pdf", 3, 0) == 10);

    char to[1100];
    snprintf(to, sizeof to, "%s/Saved.epub", dir);
    CHECK(save_to("Kids/Deep/Tale.epub", 4, to) == SAVED && file_is(to, "tale") && deletes == 0 && kr_adopt() && kd_count() == 4);
    short_read = 1; CHECK(save_to("Kids/Deep/Tale.epub", 4, to) == FAILED && file_is(to, "tale")); short_read = 0;
    CHECK(save_to("Kids/Deep/Tale.epub", 4, "/nowhere/x.epub") == FAILED && strstr(text(1), "another folder"));

    CHECK(delete("documents/Downloads/Old Book.epub", 11) == SAVED && deletes == 1 && !find_obj("Old Book.epub") && find_obj("notes.txt"));
    CHECK(file_is(text(0), "hello world") && strstr(text(0), "/deleted/Old Book.epub"));
    /* Where it came from is remembered, with its title. */
    char want[300], line[1200];
    uint64_t was = 0;
    for (uint32_t i = 0; i < kd_count(); i++) if (!strcmp(kl_now()->books[i].path, "documents/Downloads/Old Book.epub")) was = kl_key(&kl_now()->books[i]);
    snprintf(want, sizeof want, "\t%016llx\tdocuments/Downloads/Old Book.epub\tA Title\tAnn\n", (unsigned long long)was);
    CHECK(was && !strncmp(deleted(), "Old Book.epub\t11\t", 17) && strstr(deleted(), want));
    CHECK(kr_adopt() == 1 && kr_adopt() == 0 && kd_count() == 3 && !listed("documents/Downloads/Old Book.epub"));
    /* Never without a good copy first, never a different file, never a folder. */
    short_read = 1; CHECK(delete("Top.pdf", 3) == FAILED && deletes == 1); short_read = 0;
    gone = 1; CHECK(delete("Top.pdf", 3) == FAILED && deletes == 1); gone = 0;
    CHECK(delete("Top.pdf", 4) == FAILED && delete("Kids", 0) == FAILED && delete("system/secret.pdf", 1) == FAILED && deletes == 1);
    wont_delete = 1; CHECK(delete("Top.pdf", 3) == FAILED && strstr(text(1), "didn’t delete") && find_obj("Top.pdf")); wont_delete = 0;
    CHECK(kd_count() == 3);
    /* A second book with the same name gets its own copy: "Top (2).pdf" is already the refused one. */
    CHECK(delete("Top.pdf", 3) == SAVED && strstr(text(0), "Top (2).pdf") && file_is(text(0), "top"));

    /* The files in the folder are the truth: one without a note is listed, a note without its file is not. */
    CHECK(strstr(deleted(), "Top (2).pdf\t3\t") && strstr(deleted(), "\tTop.pdf\tA Title\tAnn\n"));
    put_file("deleted/Loose.epub", "loose", 5); put_file("deleted/notes.xyz", "x", 1); put_file("deleted/Old Book.epub", "replaced", 8);
    CHECK(strstr(deleted(), "Loose.epub\t5\t") && !strstr(deleted(), "notes.xyz") && strstr(deleted(), "Old Book.epub\t8\t") && !strstr(deleted(), "Downloads/Old Book"));
    snprintf(line, sizeof line, "%s/deleted/Old Book.epub", dir); unlink(line);
    CHECK(!strstr(deleted(), "Old Book") && mb_clock(0, 0) / 10000 <= 1970);
    /* A free name for a copy, in any folder. */
    put_file("Twice.epub", "a", 1); put_file("Twice (2).epub", "b", 1);
    line[mb_fresh((const uint8_t *)dir, strlen(dir), (const uint8_t *)"Twice.epub", 10, (uint8_t *)line, sizeof line - 1)] = 0;
    CHECK(strstr(line, "/Twice (3).epub") && !mb_fresh((const uint8_t *)dir, strlen(dir), (const uint8_t *)"../x.epub", 9, (uint8_t *)line, sizeof line));

    /* Covers and titles from inside a real, small EPUB. */
    if (argc > 1) {
        FILE *f = fopen(argv[1], "rb");
        static char epub[400000];
        size_t n = f ? fread(epub, 1, sizeof epub, f) : 0;
        if (f) fclose(f);
        for (int i = 0; i < 2; i++) {
            Obj *o = &objs[nobj++];
            *o = (Obj){.id = 50 + (uint32_t)i, .parent = 2, .size = n, .data = malloc(n)};
            snprintf(o->name, sizeof o->name, "Book%d.epub", i);
            memcpy(o->data, epub, n);
        }
        /* A book to repair must really be what its new name says. */
        char spot[1200];
        spot[mb_repair_place((const uint8_t *)"Real.epub", 9, (uint8_t *)spot, sizeof spot - 1)] = 0;
        put_file("data/repair/Real.epub", epub, n);
        struct stat st;
        CHECK(strstr(spot, "/data/repair/Real.epub") && bp_ready((const uint8_t *)spot, strlen(spot)) == 1 && !stat(spot, &st) && st.st_mtime == 1000000000);
        put_file("data/repair/Cut.epub", epub, n / 2); put_file("data/repair/Real.pdf", epub, n); put_file("data/repair/Real.txt", epub, n);
        for (int i = 0; i < 3; i++) { static const char *const bad[] = {"Cut.epub", "Real.pdf", "Real.txt"}; snprintf(spot, sizeof spot, "%s/data/repair/%s", dir, bad[i]); CHECK(bp_ready((const uint8_t *)spot, strlen(spot)) == 0); }
        put_file("data/repair/Words.epub", "once upon a time, and then a good while longer, there was a book that was only text", 80);
        snprintf(spot, sizeof spot, "%s/data/repair/Words.epub", dir);
        CHECK(bp_ready((const uint8_t *)spot, strlen(spot)) == 0 && mb_repair_done((const uint8_t *)"Words.epub", 10) == 1 && access(spot, F_OK) && mb_repair_done((const uint8_t *)"../library.txt", 14) == 0);
        CHECK(read_all() == READY && kd_adopt());
        CHECK(kc_start() > 0);
        while (kc_running()) usleep(2000);
        uint64_t key = 0, twin = 0;
        for (uint32_t i = 0; i < kd_count(); i++) {
            if (strstr(kl_now()->books[i].path, "Book0")) key = kl_key(&kl_now()->books[i]);
            if (strstr(kl_now()->books[i].path, "Book1")) twin = kl_key(&kl_now()->books[i]);
        }
        char t[100] = {0};
        kc_text(key, 0, (uint8_t *)t, 99);
        CHECK(!strcmp(t, "A Real Title") && kc_number(key, 0) == 1 && kc_number(key, 2) && kc_number(key, 2) == kc_number(twin, 2));
        static uint8_t px[118 * 170 * 4];
        CHECK(kc_pixels(key, 118, 170, px, sizeof px) == 1 && px[0] > 150 && px[1] < 90 && kc_pixels(key, 118, 170, px, 10) == 0 && kc_pixels(12345, 118, 170, px, sizeof px) == 0);
        CHECK(kc_start() == 0 && kc_left() == 0);
    }
    wait_free();
    CHECK(opens == releases);
    reset();
    kl_clear(kl_now());
    printf("%d of %d checks passed\n", checks - failures, checks);
    return failures != 0;
}
