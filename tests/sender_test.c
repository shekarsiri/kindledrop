/* Runs kindle_sender.c against a pretend Kindle. Run with tests/run.sh. */
#include "fake_kindle.h"
#include <pthread.h>

uint32_t ks_start(const uint8_t *, size_t, const uint8_t *, size_t, const uint8_t *, size_t, uint32_t);
uint32_t ks_state(void), ks_finish(void), ks_can_retry(void), ks_adopt(void);
uint64_t ks_sent(void), ks_error(uint8_t *, size_t), ks_file_size(const uint8_t *, size_t);
enum { DONE = 3, DUPLICATE = 4, NAME_TAKEN = 5, FAILED = 6 };

static int let_go;
static void *hold(void *unused) { (void)unused; usleep(200000); let_go = 1; ku_give_back(); return NULL; }

static uint32_t make_folder;
static uint32_t start(const char *path, const char *folder, const char *name) {
    return ks_start((const uint8_t *)path, strlen(path), (const uint8_t *)folder, strlen(folder), (const uint8_t *)name, strlen(name), make_folder);
}
static uint32_t run(const char *path) {
    if (!start(path, "documents/Downloads", "")) return 99;
    ks_finish();
    return ks_state();
}
static const char *why(void) { static char e[400]; e[ks_error((uint8_t *)e, sizeof e - 1)] = 0; return e; }
#define CHECK(x) do { checks++; if (!(x)) { failures++; printf("FAILED line %d: %s (state %u, \"%s\")\n", __LINE__, #x, ks_state(), why()); } } while (0)

int main(void) {
    if (!start_tests()) return 2;
    static char big[300000];
    for (size_t i = 0; i < sizeof big; i++) big[i] = (char)(i * 31 + i / 7);

    reset(); CHECK(run(put_file("New.epub", big, sizeof big)) == DONE);
    CHECK(sends == 1 && objs[nobj - 1].parent == 2 && !strcmp(objs[nobj - 1].name, "New.epub") && !memcmp(objs[nobj - 1].data, big, sizeof big));
    CHECK(ks_sent() == sizeof big);

    reset(); CHECK(run(put_file("old BOOK.epub", "hello world", 11)) == DUPLICATE && sends == 0);
    reset(); CHECK(run(put_file("Old Book.epub", "different size", 14)) == NAME_TAKEN && sends == 0);
    /* The Mac's two-character é must match the Kindle's one-character é. */
    reset(); CHECK(run(put_file("Cafe\xcc\x81.epub", "coffee", 6)) == DUPLICATE && sends == 0);
    reset(); CHECK(run(put_file("The\xcc\x81 Rouge.epub", "tea", 3)) == DONE && !strcmp(objs[nobj - 1].name, "Th\xc3\xa9 Rouge.epub"));
    reset(); CHECK(run(put_file("Why? A \"Q\": B.epub", "x", 1)) == DONE && !strcmp(objs[nobj - 1].name, "Why_ A _Q__ B.epub"));
    reset(); CHECK(run(put_file("\xe0\xb0\xa4\xe0\xb1\x86\xe0\xb0\xb2\xe0\xb1\x81\xe0\xb0\x97\xe0\xb1\x81.epub", "x", 1)) == DONE);

    reset(); corrupt = 1; CHECK(run(put_file("Bad.epub", big, sizeof big)) == FAILED && strstr(why(), "match"));
    reset(); short_read = 1; CHECK(run(put_file("Short.epub", big, sizeof big)) == FAILED && strstr(why(), "match"));
    reset(); cut_send = 1; CHECK(run(put_file("Cut.epub", big, sizeof big)) == FAILED && strstr(why(), "part way"));
    reset(); list_error = 1; CHECK(run(put_file("L.epub", "x", 1)) == FAILED && sends == 0);
    reset(); no_downloads = 1; CHECK(run(put_file("N.epub", "x", 1)) == FAILED && sends == 0 && strstr(why(), "Downloads"));
    reset(); free_bytes = 1000; CHECK(run(put_file("Full.epub", "x", 1)) == FAILED && sends == 0 && strstr(why(), "space"));
    reset(); locked = 1; CHECK(run(put_file("Locked.epub", "x", 1)) == FAILED && sends == 0);
    reset(); CHECK(run(put_file("Empty.epub", "", 0)) == FAILED && sends == 0);
    reset(); CHECK(run(put_file("photo.jpg", "x", 1)) == FAILED && sends == 0);
    reset(); CHECK(run("/tmp") == FAILED && strstr(why(), "folder") && sends == 0);
    reset(); CHECK(run("/nowhere/none.epub") == FAILED && sends == 0);
    reset(); CHECK(run(dir) == FAILED && sends == 0);

    /* A copy cut off part way is replaced when the same file is sent again... */
    char cut[1024];
    reset(); cut_send = 1; snprintf(cut, sizeof cut, "%s", put_file("Again.epub", big, sizeof big));
    CHECK(run(cut) == FAILED && ks_can_retry() && find_obj("Again.epub")->size == sizeof big / 2);
    cut_send = 0; CHECK(run(cut) == DONE && deletes == 1 && find_obj("Again.epub")->size == sizeof big && !memcmp(find_obj("Again.epub")->data, big, sizeof big));
    /* ...but once it is done, the note is gone and the finished book is never touched. */
    CHECK(run(cut) == DUPLICATE && deletes == 1);
    /* Not when the leftover is not the beginning of this file. */
    reset(); cut_send = 1; run(cut); cut_send = 0; find_obj("Again.epub")->data[100] ^= 1;
    CHECK(run(cut) == NAME_TAKEN && deletes == 0 && sends == 1);
    /* Not when the file on the Mac changed since. */
    reset(); cut_send = 1; run(cut); cut_send = 0; big[sizeof big - 1] ^= 1; put_file("Again.epub", big, sizeof big);
    CHECK(run(cut) == NAME_TAKEN && deletes == 0);
    /* Not when someone else's book happens to be the beginning of this file. */
    reset(); CHECK(run(put_file("Old Book.epub", "hello world, again", 18)) == NAME_TAKEN && deletes == 0);
    /* A copy that did finish but could not be checked is checked now, not sent again. */
    reset(); fail_check = 1; CHECK(run(cut) == FAILED && ks_can_retry()); fail_check = 0;
    CHECK(run(cut) == DONE && sends == 1 && deletes == 0);
    /* When the Kindle won't remove it, say so and send nothing. */
    reset(); cut_send = 1; run(cut); cut_send = 0; wont_delete = 1;
    CHECK(run(cut) == FAILED && sends == 1 && strstr(why(), "remove"));

    /* Another folder, another name, and the list on the Mac. */
    reset(); add(5, 1, 1, "Kids", NULL);
    CHECK(start(cut, "documents/Kids", "Put Back.epub") == 1); ks_finish();
    CHECK(ks_state() == DONE && find_obj("Put Back.epub")->parent == 5);
    uint32_t had = kl_now()->count;
    CHECK(ks_adopt() == 1 && ks_adopt() == 0 && kl_now()->count == had + 1 && !strcmp(kl_now()->books[had].path, "documents/Kids/Put Back.epub"));
    CHECK(kl_now()->books[had].added == 1700000000 + find_obj("Put Back.epub")->id);
    reset(); CHECK(start(cut, "documents/Missing", "") == 1); ks_finish(); CHECK(ks_state() == FAILED && sends == 0 && strstr(why(), "Missing"));

    /* Only one use of the Kindle at a time. */
    reset(); slow = 1;
    char one[1024]; snprintf(one, sizeof one, "%s", put_file("One.epub", "one", 3));
    CHECK(start(one, "documents/Downloads", "") == 1);
    CHECK(start(one, "documents/Downloads", "") == 0 && ku_take() == 0);
    ks_finish(); CHECK(ks_state() == DONE && sends == 1);
    /* Quitting also waits for a read, which holds the same lock. */
    CHECK(ku_take() == 1);
    pthread_t reader; pthread_create(&reader, NULL, hold, NULL);
    ks_finish(); CHECK(let_go == 1);
    pthread_join(reader, NULL);
    /* Putting a deleted book back makes its folder again, every level of it, but only in documents. */
    reset(); const char *back = put_file("Back.epub", "back again", 10);
    CHECK(start(back, "documents/Kids/Deep", "") && ks_finish() && ks_state() == FAILED && sends == 0 && folders_made == 0);
    make_folder = 1;
    CHECK(start(back, "documents/Kids/Deep", "") && ks_finish() && ks_state() == DONE && folders_made == 2 && find_obj("Kids")->parent == 1 && find_obj("Deep")->parent == find_obj("Kids")->id && find_obj("Back.epub")->parent == find_obj("Deep")->id);
    CHECK(start(back, "Kids", "") && ks_finish() && ks_state() == FAILED && start(back, "documents/../x", "") && ks_finish() && ks_state() == FAILED && start(back, "documents/a:b", "") && ks_finish() && ks_state() == FAILED && folders_made == 2);
    make_folder = 0;
    CHECK(opens == releases);
    CHECK(ks_file_size((const uint8_t *)one, strlen(one)) == 3 && ks_file_size((const uint8_t *)dir, strlen(dir)) == 0);

    reset();
    printf("%d of %d checks passed\n", checks - failures, checks);
    return failures != 0;
}
