/* The books in Deleted Books on this Mac, and where on the Kindle each came from.
 *
 * The files in the folder are the truth. deleted.txt only adds what a file can't tell: one line
 * for each book, with its file name, size, when it was deleted, the key of its cover, where it
 * was on the Kindle, its title and its author. */
#include "mac_deleted.h"
#include "kindle_usb.h"
#include "mac_files.h"
#include <dirent.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER; /* the notes are written by a worker and read by the window */

static char *read_notes(char *file, size_t cap) {
    size_t len;
    return mf_path(MF_DATA, "deleted.txt", file, cap) ? (char *)mf_read(file, 16u << 20, &len) : NULL;
}

static int size_of(const char *leaf, struct stat *st) {
    char path[4096];
    return mf_path(MF_DELETED, leaf, path, sizeof path) && !lstat(path, st) && S_ISREG(st->st_mode);
}

/* True when `line` is about the file `leaf` with `size` bytes. */
static int is_about(const char *line, const char *leaf, uint64_t size) {
    char start[1300];
    int n = snprintf(start, sizeof start, "%s\t%" PRIu64 "\t", leaf, size);
    return n > 0 && (size_t)n < sizeof start && !strncmp(line, start, (size_t)n);
}

static void put_text(FILE *f, const char *s) { for (; *s; s++) fputc(*s == '\t' || *s == '\n' || *s == '\r' ? ' ' : *s, f); }

int mb_note(const char *copy, const char *path, uint64_t size, uint64_t key, const char *title, const char *author) {
    const char *leaf = ku_name(copy);
    if (strpbrk(leaf, "\t\n") || strpbrk(path, "\t\n")) return 0;
    char file[4096], *line, *out = NULL;
    size_t len = 0;
    pthread_mutex_lock(&g_lock);
    char *text = read_notes(file, sizeof file), *rest = text;
    FILE *f = open_memstream(&out, &len);
    int ok = f != NULL;
    if (f) {
        fprintf(f, "%s\t%" PRIu64 "\t%lld\t%016" PRIx64 "\t%s\t", leaf, size, (long long)time(NULL), key, path);
        put_text(f, title);
        fputc('\t', f);
        put_text(f, author);
        fputc('\n', f);
        /* Forget the ones whose file is gone. */
        while (text && (line = strsep(&rest, "\n"))) {
            char *tab = strchr(line, '\t');
            struct stat st;
            if (!tab) continue;
            *tab = 0;
            int keep = strcmp(line, leaf) && size_of(line, &st);
            *tab = '\t';
            if (keep) fprintf(f, "%s\n", line);
        }
        ok = !fclose(f) && mf_path(MF_DATA, "deleted.txt", file, sizeof file) && mf_write(file, out, len);
    }
    pthread_mutex_unlock(&g_lock);
    free(out);
    free(text);
    return ok;
}

/* The books in the folder, one line each, as in deleted.txt. Without a note, the last four fields are empty. */
uint64_t mb_list(uint8_t *out, size_t cap) {
    char file[4096], *text = NULL, *all = NULL;
    size_t len = 0;
    DIR *d = mf_path(MF_DELETED, "", file, sizeof file) ? opendir(file) : NULL;
    FILE *f = d ? open_memstream(&all, &len) : NULL;
    pthread_mutex_lock(&g_lock);
    if (f) text = read_notes(file, sizeof file);
    for (struct dirent *e; f && (e = readdir(d));) {
        struct stat st;
        if (!ku_is_book(e->d_name) || strpbrk(e->d_name, "\t\n") || !size_of(e->d_name, &st) || !st.st_size) continue;
        const char *found = NULL, *end = NULL;
        for (const char *line = text; line && *line; line = end ? end + 1 : NULL) {
            end = strchr(line, '\n');
            if (is_about(line, e->d_name, (uint64_t)st.st_size)) { found = line; break; }
        }
        if (found && end) fprintf(f, "%.*s\n", (int)(end - found), found);
        else fprintf(f, "%s\t%lld\t%lld\t\t\t\t\n", e->d_name, (long long)st.st_size, (long long)st.st_mtimespec.tv_sec);
    }
    pthread_mutex_unlock(&g_lock);
    if (f) fclose(f);
    if (d) closedir(d);
    if (out && cap && all) memcpy(out, all, len < cap ? len : cap);
    free(all);
    free(text);
    return len;
}

/* The folder itself, without a slash at the end. */
uint64_t mb_folder(uint8_t *out, size_t cap) {
    char path[4096];
    if (!mf_path(MF_DELETED, "", path, sizeof path)) return 0;
    size_t n = strlen(path) - 1;
    if (out && cap) memcpy(out, path, n < cap ? n : cap);
    return n;
}

/* The day and time of a moment, on this Mac's clock: 20261228 (0) or 1421 (1). */
uint32_t mb_clock(uint64_t when, uint32_t which) {
    time_t t = (time_t)when;
    struct tm m;
    if (!localtime_r(&t, &m)) return 0;
    return which ? (uint32_t)(m.tm_hour * 100 + m.tm_min) : (uint32_t)((m.tm_year + 1900) * 10000 + (m.tm_mon + 1) * 100 + m.tm_mday);
}

static int take(char *out, size_t cap, const uint8_t *in, size_t len) {
    if (!len || len >= cap || memchr(in, 0, len)) return 0;
    memcpy(out, in, len);
    out[len] = 0;
    return 1;
}

/* A name in `folder` on the Mac that nothing has yet, from `name`: "Dune (2).epub". */
uint64_t mb_fresh(const uint8_t *folder, size_t folder_len, const uint8_t *name, size_t name_len, uint8_t *out, size_t cap) {
    char dir[4096], leaf[1024], path[4096];
    if (!take(dir, sizeof dir, folder, folder_len) || !take(leaf, sizeof leaf, name, name_len) || strchr(leaf, '/') || !mf_fresh_in(dir, leaf, path, sizeof path)) return 0;
    size_t n = strlen(path);
    if (out && cap) memcpy(out, path, n < cap ? n : cap);
    return n;
}

/* Where a book waits on the Mac while it gets its right name. */
uint64_t mb_repair_place(const uint8_t *name, size_t len, uint8_t *out, size_t cap) {
    char leaf[1024], inside[1100], path[4096];
    if (!take(leaf, sizeof leaf, name, len) || strchr(leaf, '/')) return 0;
    snprintf(inside, sizeof inside, "repair/%s", leaf);
    if (!mf_path(MF_DATA, inside, path, sizeof path)) return 0;
    size_t n = strlen(path);
    if (out && cap) memcpy(out, path, n < cap ? n : cap);
    return n;
}
/* Removes such a file. Nothing outside that folder. */
uint32_t mb_repair_done(const uint8_t *name, size_t len) {
    char path[4096];
    uint64_t n = mb_repair_place(name, len, (uint8_t *)path, sizeof path - 1);
    if (!n || n >= sizeof path) return 0;
    path[n] = 0;
    return !unlink(path);
}
