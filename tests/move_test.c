/* Runs the mover against a pretend Kindle. Run with tests/run.sh. */
#include "fake_kindle.h"
#include "../kindle_details.h"
#include <sys/stat.h>

uint32_t km_start(const uint8_t *, size_t, uint64_t, const uint8_t *, size_t, const uint8_t *, size_t, const uint8_t *, size_t, const uint8_t *, size_t, uint32_t, uint32_t);
uint32_t km_state(void), km_adopt(void), km_can_retry(void);
uint64_t km_got(void), km_error(uint8_t *, size_t);
uint64_t kc_text(uint64_t, uint32_t, uint8_t *, size_t), kc_number(uint64_t, uint32_t);
enum { MOVED = 4, FAILED = 5, READ = 6 };
static const char *why(void) { static char e[400]; e[km_error((uint8_t *)e, sizeof e - 1)] = 0; return e; }
#define CHECK(x) do { checks++; if (!(x)) { failures++; printf("FAILED line %d: %s (state %u, \"%s\")\n", __LINE__, #x, km_state(), why()); } } while (0)
#define S(x) (const uint8_t *)(x), strlen(x)

static uint32_t move(const char *path, uint64_t size, const char *folder) {
    km_start(S(path), size, S(folder), S("The Tale"), S("Ann Author"), S("Kids"), 7, 1);
    while (!ku_take()) usleep(2000);
    ku_give_back();
    return km_state();
}
/* The bytes of the file `name` in the folder with this id. */
static const char *held(uint32_t parent, const char *name) {
    static char b[100];
    for (int i = 0; i < nobj; i++) if (objs[i].parent == parent && !strcmp(objs[i].name, name)) { snprintf(b, sizeof b, "%.*s", (int)objs[i].size, (char *)objs[i].data); return b; }
    return "";
}
static uint32_t folder(const char *name) { for (int i = 0; i < nobj; i++) if (objs[i].dir && objs[i].parent == 1 && !strcasecmp(objs[i].name, name)) return objs[i].id; return 0; }
uint64_t km_notes(uint8_t *, size_t);
static int noted(void) { return km_notes(NULL, 0) > 0; }
static int left_over(void) { char p[1100]; snprintf(p, sizeof p, "%s/data/moving.tmp", dir); return access(p, F_OK) == 0; }
static void mkdir_covers(void) { char p[1100]; snprintf(p, sizeof p, "%s/covers", dir); mkdir(p, 0755); }
static void fresh(void) {
    reset();
    add(11, LIBMTP_FILES_AND_FOLDERS_ROOT, 1, "Kids", NULL);
    add(13, 11, 0, "Tale.epub", "once upon a time");
    add(14, LIBMTP_FILES_AND_FOLDERS_ROOT, 0, "Top.pdf", "top");
    kl_clear(kl_now());
    kl_add(kl_now(), "Kids/Tale.epub", 16, 1700000013, 13);
}

int main(void) {
    if (!start_tests()) return 2;
    fresh();
    /* The cover, and what the window showed, go along. Its record is read before the first move. */
    char line[300], jpg[100];
    uint64_t was = kl_key(&kl_now()->books[0]);
    mkdir_covers();
    snprintf(line, sizeof line, "%016llx\t1\t0\t0000000000000009\t\t\t\n", (unsigned long long)was);
    put_file("covers/details-1.txt", line, strlen(line));
    snprintf(jpg, sizeof jpg, "covers/%016llx.jpg", (unsigned long long)was);
    put_file(jpg, "jpeg", 4);
    /* A new folder is made once, and the list follows the book. */
    CHECK(move("Kids/Tale.epub", 16, "documents/Kids") == MOVED && folders_made == 1 && copies == 1 && deletes == 1 && km_got() == 32);
    CHECK(!strcmp(held(folder("Kids"), "Tale.epub"), "once upon a time") && !*held(11, "Tale.epub") && !noted() && !left_over());
    CHECK(km_adopt() == 1 && km_adopt() == 0 && kl_now()->count == 1 && !strcmp(kl_now()->books[0].path, "documents/Kids/Tale.epub") && kl_now()->books[0].size == 16);
    uint64_t now = kl_key(&kl_now()->books[0]);
    char t[50] = "", at[1200];
    snprintf(at, sizeof at, "%s/covers/%016llx.jpg", dir, (unsigned long long)now);
    t[kc_text(now, 0, (uint8_t *)t, sizeof t - 1)] = 0;
    CHECK(now != was && !strcmp(t, "The Tale") && kc_number(now, 0) == 1 && kc_number(now, 1) == 7 && kc_number(now, 2) == 9 && access(at, F_OK) == 0);
    /* A book made from another gets a copy of its cover and titles; the first keeps its own. */
    uint32_t kc_like(uint64_t, uint64_t);
    CHECK(kc_like(now, 77) == 1 && kc_number(77, 0) == 1 && kc_number(77, 2) == 0 && kc_number(now, 0) == 1 && access(at, F_OK) == 0);
    memset(t, 0, sizeof t);
    kc_text(77, 0, (uint8_t *)t, sizeof t - 1);
    CHECK(!strcmp(t, "The Tale") && kc_like(now, 77) == 0 && kc_like(12345, 78) == 0 && kc_text(78, 0, NULL, 0) == 0);
    kc_carry(12345, 6, "a", "b", "c", 1);
    CHECK(kc_text(6, 0, NULL, 0) == 0);
    CHECK(move("Top.pdf", 3, "documents/kids") == MOVED && folders_made == 1 && !strcmp(held(folder("Kids"), "Top.pdf"), "top"));

    /* Whatever goes wrong, the original stays. */
#define STAYS() (!strcmp(held(11, "Tale.epub"), "once upon a time") && !left_over())
    fresh(); wont_copy = 1; CHECK(move("Kids/Tale.epub", 16, "documents/Downloads") == FAILED && STAYS() && deletes == 0 && km_can_retry());
    fresh(); corrupt_copy = 1; CHECK(move("Kids/Tale.epub", 16, "documents/Downloads") == FAILED && STAYS() && !*held(2, "Tale.epub") && strstr(why(), "didn’t match"));
    fresh(); fail_check = 1; CHECK(move("Kids/Tale.epub", 16, "documents/Downloads") == FAILED && STAYS() && deletes == 0);
    fresh(); short_read = 1; CHECK(move("Kids/Tale.epub", 16, "documents/Downloads") == FAILED && STAYS() && copies == 0);
    fresh(); gone = 1; CHECK(move("Kids/Tale.epub", 16, "documents/Downloads") == FAILED && copies == 0 && deletes == 0);
    fresh(); locked = 1; CHECK(move("Kids/Tale.epub", 16, "documents/Downloads") == FAILED && copies == 0);
    fresh(); free_bytes = 100; CHECK(move("Kids/Tale.epub", 16, "documents/Downloads") == FAILED && strstr(why(), "free space") && copies == 0);
    fresh(); list_error = 1; CHECK(move("Kids/Tale.epub", 16, "documents/Downloads") == FAILED && STAYS() && copies == 0);
    fresh(); wont_delete = 1; CHECK(move("Kids/Tale.epub", 16, "documents/Downloads") == FAILED && STAYS() && strstr(why(), "old copy"));
    /* ...and trying again finishes it, without a second copy. */
    wont_delete = 0; CHECK(move("Kids/Tale.epub", 16, "documents/Downloads") == MOVED && copies == 1 && !*held(11, "Tale.epub") && !strcmp(held(2, "Tale.epub"), "once upon a time"));

    kl_add(kl_now(), "documents/Downloads/Tale.epub", 16, 1, 1);
    CHECK(km_adopt() == 1 && kl_now()->count == 1);

    /* An incomplete copy of its own is replaced, but nothing else with that name ever is. */
    fresh(); cut_copy = 1; CHECK(move("Kids/Tale.epub", 16, "documents/Downloads") == FAILED && STAYS() && noted() && !strcmp(held(2, "Tale.epub"), "once upo"));
    cut_copy = 0; CHECK(move("Kids/Tale.epub", 16, "documents/Downloads") == MOVED && !strcmp(held(2, "Tale.epub"), "once upon a time") && !*held(11, "Tale.epub"));
    fresh(); add(20, 2, 0, "Tale.epub", "once upo"); CHECK(move("Kids/Tale.epub", 16, "documents/Downloads") == FAILED && STAYS() && deletes == 0 && copies == 0 && !km_can_retry());
    fresh(); add(20, 2, 0, "tale.EPUB", "another story"); CHECK(move("Kids/Tale.epub", 16, "documents/Downloads") == FAILED && STAYS() && deletes == 0 && copies == 0);
    fresh(); add(20, 2, 0, "Tale.epub", "once upon a TIME"); CHECK(move("Kids/Tale.epub", 16, "documents/Downloads") == FAILED && STAYS() && deletes == 0 && !strcmp(held(2, "Tale.epub"), "once upon a TIME"));
    fresh(); cut_copy = 1; move("Kids/Tale.epub", 16, "documents/Downloads"); cut_copy = 0;
    for (int i = 0; i < nobj; i++) if (objs[i].parent == 2 && !strcmp(objs[i].name, "Tale.epub")) objs[i].data[0] = 'X';
    deletes = 0; CHECK(move("Kids/Tale.epub", 16, "documents/Downloads") == FAILED && STAYS() && deletes == 0);

    /* Two unfinished moves are both remembered, and each is forgotten once finished. */
    fresh(); move("Kids/Tale.epub", 16, "documents/Downloads"); fresh();
    cut_copy = 1; move("Kids/Tale.epub", 16, "documents/Downloads"); move("Top.pdf", 3, "documents/Downloads"); cut_copy = 0;
    char all[500] = ""; all[km_notes((uint8_t *)all, sizeof all - 1)] = 0;
    CHECK(strstr(all, "\tKids/Tale.epub\t16\n") && strstr(all, "\tTop.pdf\t3\n"));
    CHECK(move("Kids/Tale.epub", 16, "documents/Downloads") == MOVED && move("Top.pdf", 3, "documents/Downloads") == MOVED && !noted());

    /* Between folders in documents, into a folder in a folder, and out of any folder. */
#define OLD "documents/Downloads/Old Book.epub"
#define OLD_STAYS() (!strcmp(held(2, "Old Book.epub"), "hello world") && deletes == 0)
    fresh(); CHECK(move(OLD, 11, "documents/Downloads/Items/Deep") == MOVED && folders_made == 2 && find_obj("Items")->parent == 2 && find_obj("Deep")->parent == find_obj("Items")->id
        && !strcmp(held(find_obj("Deep")->id, "Old Book.epub"), "hello world") && !*held(2, "Old Book.epub") && deletes == 1);
    CHECK(move("documents/Downloads/Items/Deep/Old Book.epub", 11, "documents") == MOVED && folders_made == 2 && !strcmp(held(1, "Old Book.epub"), "hello world") && deletes == 2);
    /* Never into the folder it is in, however that is written: the book would be its own copy. */
    fresh(); CHECK(move(OLD, 11, "documents/Downloads") == FAILED && OLD_STAYS() && copies == 0 && strstr(why(), "already in") && !km_can_retry());
    fresh(); CHECK(move(OLD, 11, "Documents/DOWNLOADS") == FAILED && OLD_STAYS() && copies == 0);
    fresh(); add(30, 2, 1, "Items", NULL); add(31, 30, 0, "In.epub", "inside");
    CHECK(move("documents/Downloads/Items/In.epub", 6, "documents/downloads/items") == FAILED && !strcmp(held(30, "In.epub"), "inside") && deletes == 0 && copies == 0 && folders_made == 0);
    /* The same name and size in the other folder: only an equal file counts as the copy. */
    fresh(); add(30, 2, 1, "Items", NULL); add(31, 30, 0, "Old Book.epub", "hello worlD");
    CHECK(move(OLD, 11, "documents/Downloads/Items") == FAILED && OLD_STAYS() && !strcmp(held(30, "Old Book.epub"), "hello worlD"));
    /* A book that was read or written on stays, asked afresh, and no folder is made for it. */
    fresh(); add(40, 2, 1, "Old Book.sdr", NULL); add(41, 40, 0, "Old Book.yjr", "x");
    CHECK(move(OLD, 11, "documents/New") == READ && OLD_STAYS() && copies == 0 && folders_made == 0 && strstr(why(), "reading place") && km_adopt() == 0);
    fresh(); add(40, LIBMTP_FILES_AND_FOLDERS_ROOT, 1, ".notebooks", NULL); add(42, 2, 1, "Old Book.sdr", NULL); add(43, 42, 1, "kpp_1a2b3c4d-1111-4222-8333-444455556666", NULL); add(41, 40, 1, "1a2b3c4d-1111-4222-8333-444455556666!!PDOC!!notebook", NULL);
    CHECK(move(OLD, 11, "documents/New") == READ && OLD_STAYS() && copies == 0 && strstr(why(), "notes"));
    fresh(); add(40, 2, 1, "Old Book.sdr", NULL); add(41, 40, 1, "0123abcd!!PDOC", NULL); add(42, 41, 0, "book.kdf", "x"); add(43, 41, 1, "book.sdr", NULL); add(44, 43, 0, "bookab12.yjr", "x");
    CHECK(move(OLD, 11, "documents/New") == READ && OLD_STAYS() && copies == 0 && folders_made == 0);
    fresh(); list_error = 1; CHECK(move(OLD, 11, "documents/New") == FAILED && OLD_STAYS() && copies == 0 && folders_made == 0);
    /* From outside documents it goes along even then: the Kindle can't show it where it is. */
    fresh(); add(40, 11, 1, "Tale.sdr", NULL); add(41, 40, 0, "Tale.yjr", "x"); CHECK(move("Kids/Tale.epub", 16, "documents/Downloads") == MOVED);
    /* Whatever goes wrong inside documents, the original stays too. */
    fresh(); corrupt_copy = 1; CHECK(move(OLD, 11, "documents/New") == FAILED && !strcmp(held(2, "Old Book.epub"), "hello world") && !*held(folder("New"), "Old Book.epub"));
    fresh(); cut_copy = 1; CHECK(move(OLD, 11, "documents/New") == FAILED && OLD_STAYS() && noted());
    cut_copy = 0; CHECK(move(OLD, 11, "documents/New") == MOVED && !strcmp(held(folder("New"), "Old Book.epub"), "hello world") && !noted());

    /* Only books, only into documents, never into one of the Kindle's own folders. */
    fresh();
    CHECK(move("Kids/Tale.epub", 15, "documents/Downloads") == FAILED && move("Kids/Tale.epub", 16, "Kids") == FAILED && move("Kids/Tale.epub", 16, "documentsX") == FAILED);
    CHECK(move("Kids/Tale.epub", 16, "documents/") == FAILED && move("Kids/Tale.epub", 16, "documents//a") == FAILED && move("Kids/Tale.epub", 16, "documents/a/../b") == FAILED && move("Kids/secret.db", 16, "documents/Downloads") == FAILED);
    CHECK(move("Kids/Tale.epub", 16, "documents/Old Book.sdr") == FAILED && move("Kids/Tale.epub", 16, "documents/a\nb") == FAILED && move("Kids/Tale.epub", 16, "documents/what?") == FAILED && move("Kids/Tale.epub", 16, "documents/dot.") == FAILED);
    CHECK(copies == 0 && deletes == 0 && folders_made == 0);
    CHECK(opens == releases);

    printf("mover: %d of %d checks passed\n", checks - failures, checks);
    return failures != 0;
}
