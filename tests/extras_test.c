/* Runs the clean-up of extra copies, and the search for reading traces, against a pretend Kindle. */
#include "fake_kindle.h"

uint32_t ke_start(const uint8_t *, size_t, uint64_t, const uint8_t *, size_t, uint32_t);
uint32_t ke_state(void), ke_adopt(void), ke_can_retry(void), ke_stay(uint32_t);
uint64_t ke_pairs(uint8_t *, size_t), ke_got(void), ke_error(uint8_t *, size_t);
uint32_t kt_start(const uint8_t *, size_t), kt_state(void), kt_level(const uint8_t *, size_t);
enum { CLEAN = 2, FAILED = 3 };
static const char *why(void) { static char e[400]; e[ke_error((uint8_t *)e, sizeof e - 1)] = 0; return e; }
#define CHECK(x) do { checks++; if (!(x)) { failures++; printf("FAILED line %d: %s (state %u, \"%s\")\n", __LINE__, #x, ke_state(), why()); } } while (0)
#define S(x) (const uint8_t *)(x), strlen(x)
#define KEEP "documents/Downloads/Tale.epub"

static void wait_for_it(void) { while (!ku_take()) usleep(2000); ku_give_back(); }
static uint32_t clean(const char *keep, uint64_t size, const char *extras) {
    ke_start(S(keep), size, S(extras), 1);
    wait_for_it();
    return ke_state();
}
static int there(uint32_t id) { for (int i = 0; i < nobj; i++) if (objs[i].id == id) return 1; return 0; }
static void fresh(void) {
    reset();
    add(5, 2, 0, "Tale.epub", "once upon a time");
    add(11, LIBMTP_FILES_AND_FOLDERS_ROOT, 1, "Kids", NULL);
    add(13, 11, 0, "Tale.epub", "once upon a time");
    add(14, 2, 0, "Tale (1).epub", "once upon a time");
    add(15, 11, 0, "Other.epub", "once upon a TIME");
    kl_clear(kl_now());
    kl_add(kl_now(), KEEP, 16, 1, 5);
    kl_add(kl_now(), "Kids/Tale.epub", 16, 1, 13);
    kl_add(kl_now(), "documents/Downloads/Tale (1).epub", 16, 1, 14);
    kl_add(kl_now(), "Kids/Other.epub", 16, 1, 15);
}
static int left_over(void) { char p[1100]; snprintf(p, sizeof p, "%s/data/comparing.tmp", dir); return access(p, F_OK) == 0; }
/* Marks "Tale (1).epub" as read, written on, or neither. */
static void sidecar(const char *file, const char *folder) {
    add(20, 2, 1, "Tale (1).sdr", NULL);
    if (file) add(21, 20, 0, file, "x");
    if (folder) add(22, 20, 1, folder, NULL);
}
/* Waits without asking for the Kindle, which would make the search step aside. */
static uint32_t look(const char *paths) { ku_take(); ku_give_back(); kt_start(S(paths)); while (kt_state() == 1) usleep(2000); return kt_state(); }
static uint32_t level(const char *path) { return kt_level(S(path)); }

int main(void) {
    if (!start_tests()) return 2;

    fresh();
    CHECK(clean(KEEP, 16, "Kids/Tale.epub\ndocuments/Downloads/Tale (1).epub") == CLEAN && !there(13) && !there(14) && there(5) && deletes == 2 && ke_got() == 48 && !left_over());
    CHECK(ke_adopt() == 2 && ke_adopt() == 0 && kl_now()->count == 2 && ke_stay(0) == 0 && ke_stay(1) == 0);

    /* The same size, but one letter differs: both stay, and the rest still goes. */
    fresh();
    CHECK(clean(KEEP, 16, "Kids/Other.epub\nKids/Tale.epub") == CLEAN && there(15) && !there(13) && deletes == 1 && ke_stay(0) == 1 && ke_adopt() == 1);
    /* ...and the pair is remembered, once. */
    char pairs[500] = "";
    fresh(); clean(KEEP, 16, "Kids/Other.epub");
    pairs[ke_pairs((uint8_t *)pairs, sizeof pairs - 1)] = 0;
    CHECK(!strcmp(pairs, KEEP "\tKids/Other.epub\t16\n"));

    /* Read or written on: stays. The Kindle's own version of a book is neither. */
    fresh(); sidecar("Tale (1)abc.yjr", NULL); CHECK(clean(KEEP, 16, "documents/Downloads/Tale (1).epub") == CLEAN && there(14) && deletes == 0 && ke_stay(1) == 1);
    fresh(); sidecar("something.new", NULL); CHECK(clean(KEEP, 16, "documents/Downloads/Tale (1).epub") == CLEAN && there(14) && ke_stay(1) == 1);
    fresh(); sidecar("AssetDownloadMetadata.meta", "kpp_1a2b3c4d-1111-4222-8333-444455556666"); CHECK(clean(KEEP, 16, "documents/Downloads/Tale (1).epub") == CLEAN && !there(14));
    /* A reading place can be deeper, next to the Kindle's own version. That version alone is none. */
    for (int k = 0; k < 4; k++) {
        fresh(); sidecar(NULL, "0123abcd!!PDOC"); add(23, 22, 0, "book.kdf", "x"); add(24, 22, 0, "book.kdf-journal", ""); add(25, 22, 0, "ManifestFile", "x"); add(26, 22, 1, "book.sdr", NULL);
        if (k) add(27, 26, 0, k == 1 ? "bookab12.yjf" : k == 2 ? "bookab12.yjr" : "bookab12.yjr.bad_file", "x");
        CHECK(clean(KEEP, 16, "documents/Downloads/Tale (1).epub") == CLEAN && there(14) == (k > 0) && ke_stay(1) == (k > 0));
    }
    /* When the deeper folder can't be read, nothing goes. */
    fresh(); sidecar(NULL, "0123abcd!!PDOC"); add(26, 22, 1, "book.sdr", NULL); list_error = 26;
    CHECK(clean(KEEP, 16, "documents/Downloads/Tale (1).epub") != CLEAN && there(14) && deletes == 0);
    list_error = 0;
    fresh(); sidecar(NULL, "kpp_1a2b3c4d-1111-4222-8333-444455556666");
    add(30, LIBMTP_FILES_AND_FOLDERS_ROOT, 1, ".notebooks", NULL); add(31, 30, 1, "1A2B3C4D-1111-4222-8333-444455556666!!PDOC!!notebook", NULL);
    CHECK(clean(KEEP, 16, "documents/Downloads/Tale (1).epub") == CLEAN && there(14) && deletes == 0 && ke_stay(1) == 1);
    /* The same is found beforehand, for choosing which copy to keep. */
    kl_add(kl_now(), "documents/Downloads/Old Book.epub", 11, 1, 3);
    CHECK(look("documents/Downloads/Tale (1).epub\n" KEEP "\nKids/Tale.epub\nnot there.epub\ndocuments/Downloads/Old Book.epub") == 2 && level("documents/Downloads/Tale (1).epub") == 2 && level(KEEP) == 0 && level("Kids/Tale.epub") == 0 && level("x") == 0);
    objs[nobj - 1].name[0] = 'x'; add(23, 20, 0, "Tale (1).pds", "x");
    list_error = 1;
    CHECK(look("documents/Downloads/Tale (1).epub") == 3 && level("documents/Downloads/Tale (1).epub") == 2);
    list_error = 0;
    CHECK(look("documents/Downloads/Tale (1).epub") == 2 && level("documents/Downloads/Tale (1).epub") == 1);

    /* Whatever goes wrong, a copy that was not compared stays, and so does the one to keep. */
    fresh(); gone = 1; CHECK(clean(KEEP, 16, "Kids/Tale.epub") == FAILED && deletes == 0);
    fresh(); locked = 1; CHECK(clean(KEEP, 16, "Kids/Tale.epub") == FAILED && deletes == 0 && ke_can_retry());
    fresh(); short_read = 1; CHECK(clean(KEEP, 16, "Kids/Tale.epub") == FAILED && deletes == 0);
    fresh(); fail_check = 1; CHECK(clean(KEEP, 16, "Kids/Tale.epub") == FAILED && deletes == 0 && ke_can_retry());
    fresh(); list_error = 1; CHECK(clean(KEEP, 16, "documents/Downloads/Tale (1).epub") == FAILED && deletes == 0);
    fresh(); wont_delete = 1; CHECK(clean(KEEP, 16, "Kids/Tale.epub") == FAILED && there(13) && ke_adopt() == 0);
    CHECK(!left_over());
    /* Unplugged between two extra copies: the first is off the list, the second still on it. */
    fresh(); gone_after = 1; CHECK(clean(KEEP, 16, "Kids/Tale.epub\ndocuments/Downloads/Tale (1).epub") == FAILED && !there(13) && there(14) && ke_can_retry());
    CHECK(ke_adopt() == 1 && kl_now()->count == 3 && ke_adopt() == 0);
    /* The copy to keep disappears after it was read. */
    fresh(); lose_id = 5; CHECK(clean(KEEP, 16, "Kids/Tale.epub") == FAILED && there(13) && deletes == 0);
    fresh(); CHECK(clean("documents/Downloads/Gone.epub", 16, "Kids/Tale.epub") == FAILED && deletes == 0 && !ke_can_retry());

    /* Never the copy that stays, under any name; never the only one the Kindle shows; only books. */
    fresh(); add(5, 11, 0, "Same.epub", "once upon a time"); kl_add(kl_now(), "Kids/Same.epub", 16, 1, 5);
    CHECK(clean(KEEP, 16, "Kids/Same.epub") == FAILED && there(5) && deletes == 0);
    fresh();
    CHECK(clean(KEEP, 16, KEEP) == FAILED && clean(KEEP, 16, "DOCUMENTS/downloads/tale.epub") == FAILED && clean("Kids/Tale.epub", 16, KEEP) == FAILED);
    CHECK(clean(KEEP, 16, "Kids/Tale.epub\nkids/tale.epub") == FAILED && clean(KEEP, 16, "") == FAILED && clean(KEEP, 0, "Kids/Tale.epub") == FAILED);
    CHECK(clean(KEEP, 16, "Kids/Tale.epub\n") == FAILED && clean(KEEP, 16, "system/data.db") == FAILED && clean(KEEP, 15, "Kids/Tale.epub") == FAILED);
    CHECK(deletes == 0 && opens == releases);

    /* Another job goes first, and the search steps aside for it. */
    ku_take(); ku_take(); ku_give_back(); kt_start(S(KEEP)); while (kt_state() == 1) usleep(2000);
    CHECK(ku_wanted() && kt_state() == 4 && ku_take());
    ku_give_back();
    CHECK(ku_take() && !ke_start(S(KEEP), 16, S("Kids/Tale.epub"), 1) && !kt_start(S(KEEP)));
    ku_give_back();

    printf("extras: %d of %d checks passed\n", checks - failures, checks);
    return failures != 0;
}
