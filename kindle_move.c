/* Moves a book into a folder under "documents", from outside it or from another folder in it.
 *
 * The Kindle refuses to move files, so this copies: it reads the book to a file on the Mac, has
 * the Kindle copy it, compares every byte of the new copy with that file, and only then removes
 * the old one with kr_remove(). At every moment at least one complete copy is on the Kindle.
 *
 * Before copying it notes on the Mac what it is about to copy where. When that stops part way,
 * moving the same book again finds the note and removes an incomplete copy, but only if it holds
 * exactly the beginning of the book. A complete copy left behind is compared and kept.
 *
 * A book already in documents that was read or written on stays: the Kindle keeps the reading
 * place next to the file, and would lose it. */
#include "kindle_details.h"
#include "kindle_list.h"
#include "kindle_move.h"
#include "kindle_remove.h"
#include "kindle_traces.h"
#include "kindle_usb.h"
#include "mac_files.h"
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum { KM_IDLE = 0, KM_COPYING = 1, KM_CHECKING = 2, KM_REMOVING = 3, KM_DONE = 4, KM_FAILED = 5, KM_READ = 6 };
#define SPARE_BYTES (64ull << 20)
#define MAX_NOTES 500

static atomic_int g_state = KM_IDLE;
static atomic_ullong g_got;
static int g_retry; /* trying again can help */
static int g_inside, g_first; /* it is in documents already; it is the first of a run */
static char g_path[4096], g_folder[2048], g_there[4096], g_error[320];
static char g_title[1024], g_author[1024], g_series[1024];
static uint32_t g_number, g_id, g_there_id;
static uint64_t g_size, g_key, g_there_added;

static void say(const char *s) { snprintf(g_error, sizeof g_error, "%s", s); }

static int on_read(uint64_t const got, uint64_t const total, void const *const data) {
    (void)total; (void)data;
    atomic_store(&g_got, got);
    return 0;
}
static int on_compare(uint64_t const got, uint64_t const total, void const *const data) {
    (void)total; (void)data;
    atomic_store(&g_got, g_size + got);
    return 0;
}

/* moving.txt has one line for each unfinished move: where to, where from, and the size. */
static int note_line(char *out, size_t cap) {
    int n = snprintf(out, cap, "%s\t%s\t%" PRIu64, g_there, g_path, g_size);
    return n > 0 && (size_t)n < cap;
}
static char *read_notes(char *file, size_t cap) {
    size_t len;
    return mf_path(MF_DATA, "moving.txt", file, cap) ? (char *)mf_read(file, 4u << 20, &len) : NULL;
}
static int noted(void) {
    char file[4096], want[8300], *line, *text = read_notes(file, sizeof file), *rest = text;
    int yes = 0;
    while (text && note_line(want, sizeof want) && (line = strsep(&rest, "\n"))) if (!strcmp(line, want)) yes = 1;
    free(text);
    return yes;
}
/* Replaces the note for where this book goes: with this move, or with nothing. */
static int note(int on) {
    char file[4096], add[8300], *line, *out = NULL;
    size_t len = 0, n = strlen(g_there);
    char *text = read_notes(file, sizeof file), *rest = text;
    FILE *f = open_memstream(&out, &len);
    int ok = f && (!on || note_line(add, sizeof add)), kept = 0;
    if (f) {
        if (ok && on) fprintf(f, "%s\n", add);
        while (text && (line = strsep(&rest, "\n")))
            if (*line && kept < MAX_NOTES && (strncmp(line, g_there, n) || line[n] != '\t')) { fprintf(f, "%s\n", line); kept++; }
        fclose(f);
    }
    ok = ok && mf_path(MF_DATA, "moving.txt", file, sizeof file) && mf_write(file, out, len);
    free(out);
    free(text);
    return ok;
}

/* The unfinished moves, one line each. */
uint64_t km_notes(uint8_t *out, size_t cap) {
    char file[4096], *text = read_notes(file, sizeof file);
    size_t n = text ? strlen(text) : 0;
    if (out && cap) memcpy(out, text ? text : "", n < cap ? n : cap);
    free(text);
    return n;
}

static int in_documents(const char *path) { return !strncasecmp(path, "documents", 9) && (!path[9] || path[9] == '/'); }

/* Whether books may go to this folder: "documents" or a folder in it, but none of the Kindle's own. */
static int is_shelf(const char *path) {
    if (!in_documents(path) || strpbrk(path, "\n\t")) return 0;
    for (const char *p = path; p; ) {
        const char *slash = strchr(p, '/');
        size_t n = slash ? (size_t)(slash - p) : strlen(p);
        if (!n || n > 250 || *p == '.' || (n > 4 && !strncasecmp(p + n - 4, ".sdr", 4))) return 0;
        p = slash ? slash + 1 : NULL;
    }
    return 1;
}

uint32_t km_folder(LIBMTP_mtpdevice_t *dev, uint32_t storage, const char *path) {
    uint32_t id = is_shelf(path) ? ku_folder(dev, storage, path) : 0;
    if (id || !is_shelf(path) || !path[9]) return id;
    char upto[2048];
    uint32_t above = ku_folder(dev, storage, "documents");
    if ((size_t)snprintf(upto, sizeof upto, "%s", path) >= sizeof upto) return 0;
    for (char *p = upto + 10; above; ) {
        char *slash = strchr(p, '/');
        if (slash) *slash = 0;
        LIBMTP_Clear_Errorstack(dev);
        id = ku_folder(dev, storage, upto);
        if (!id) {
            /* A Kindle that stops answering is not a folder that isn't there. */
            if (LIBMTP_Get_Errorstack(dev)) { LIBMTP_Clear_Errorstack(dev); return 0; }
            char name[300];
            size_t n = strlen(p);
            if (strpbrk(p, "\\:*?\"<>|") || p[n - 1] == ' ' || p[n - 1] == '.') return 0;
            snprintf(name, sizeof name, "%s", p);
            LIBMTP_Clear_Errorstack(dev);
            LIBMTP_Create_Folder(dev, name, above, storage);
            LIBMTP_Clear_Errorstack(dev);
            id = ku_folder(dev, storage, upto);
        }
        if (!slash) return id;
        above = id;
        *slash = '/';
        p = slash + 1;
    }
    return 0;
}

/* The folder a file is in, or 0. */
static uint32_t parent_of(LIBMTP_mtpdevice_t *dev, uint32_t id) {
    LIBMTP_file_t *f = LIBMTP_Get_Filemetadata(dev, id);
    LIBMTP_Clear_Errorstack(dev);
    if (!f) return 0;
    uint32_t parent = f->parent_id ? f->parent_id : LIBMTP_FILES_AND_FOLDERS_ROOT;
    LIBMTP_destroy_file_t(f);
    return parent;
}

/* What already has this book's name in the folder. Returns 0 when the Kindle doesn't answer. */
static int look_for_name(LIBMTP_mtpdevice_t *dev, uint32_t storage, uint32_t folder, uint32_t *id, uint64_t *size, int *exact) {
    LIBMTP_Clear_Errorstack(dev);
    LIBMTP_file_t *f = LIBMTP_Get_Files_And_Folders(dev, storage, folder);
    *id = 0;
    if (!f && LIBMTP_Get_Errorstack(dev)) return 0;
    while (f) {
        LIBMTP_file_t *next = f->next;
        if (f->filename && !strcasecmp(f->filename, ku_name(g_path))) {
            *id = f->item_id;
            *size = f->filesize;
            *exact = !strcmp(f->filename, ku_name(g_path)) && f->filetype != LIBMTP_FILETYPE_FOLDER;
        }
        LIBMTP_destroy_file_t(f);
        f = next;
    }
    return 1;
}

static int move_open(LIBMTP_mtpdevice_t *dev, int fd) {
    say("The Kindle stopped answering. The book is still where it was.");
    LIBMTP_devicestorage_t *st = ku_storage(dev);
    if (!st) return KM_FAILED;
    uint32_t id = ku_file(dev, st->id, g_path, g_size, g_id);
    if (!id) { say("This book isn’t where it was on the Kindle. Read the Kindle again, then retry."); g_retry = 0; return KM_FAILED; }
    uint32_t from = parent_of(dev, id);
    if (!from) return KM_FAILED;
    /* Never into the folder it is in: there, the book would be taken for its own copy. */
    if (ku_folder(dev, st->id, g_folder) == from) { say("This book is already in that folder."); g_retry = 0; return KM_FAILED; }
    /* Answers from an earlier run may be about an earlier connection. A clean-up after this reuses these. */
    if (g_first) kt_forget();
    if (g_inside) {
        int level = kt_look(dev, st->id, g_path, id);
        if (level == KT_UNKNOWN) return KM_FAILED;
        if (level != KT_NONE) { say(level == KT_NOTES ? "Stays where it is: it has your handwritten notes" : "Stays where it is: it has your reading place"); g_retry = 0; return KM_READ; }
    }
    if (st->FreeSpaceInBytes < g_size + SPARE_BYTES) { say("Not enough free space on the Kindle."); return KM_FAILED; }
    struct stat now;
    if (LIBMTP_Get_File_To_File_Descriptor(dev, id, fd, on_read, NULL) || fstat(fd, &now) || (uint64_t)now.st_size != g_size) return KM_FAILED;

    uint32_t folder = km_folder(dev, st->id, g_folder), old = 0;
    uint64_t old_size = 0;
    int exact = 0;
    if (!folder) { snprintf(g_error, sizeof g_error, "Couldn’t make the folder %.200s on the Kindle.", ku_name(g_folder)); return KM_FAILED; }
    if (folder == from) { say("This book is already in that folder."); g_retry = 0; return KM_FAILED; }
    if (!look_for_name(dev, st->id, folder, &old, &old_size, &exact)) return KM_FAILED;
    if (old && exact && old_size < g_size && noted() && kr_is_start_of(dev, old, old_size, fd)) {
        if (!kr_remove(dev, st->id, g_there, old_size, old)) { say("Couldn’t remove the incomplete copy from the Kindle."); return KM_FAILED; }
        old = 0;
    }
    uint32_t copy = old && exact && old_size == g_size ? old : 0;
    int ours = 0;
    if (old && !copy) { say("Not moved. A different file with this name is already in that folder."); g_retry = 0; return KM_FAILED; }
    if (!copy) {
        if (!note(1)) { say("Couldn’t save a note on this Mac, so nothing was moved."); return KM_FAILED; }
        /* A slow copy can answer late: what counts is whether the whole file is there. */
        LIBMTP_Copy_Object(dev, id, st->id, folder);
        LIBMTP_Clear_Errorstack(dev);
        copy = ku_file(dev, st->id, g_there, g_size, 0);
        ours = 1;
        if (!copy) { say("The Kindle didn’t finish copying this book. It is still where it was."); return KM_FAILED; }
    }
    atomic_store(&g_state, KM_CHECKING);
    int same = copy == id ? 0 : ku_same(dev, copy, g_size, fd, on_compare);
    if (same < 0) { say("The Kindle stopped answering before the copy was checked. The book is still where it was."); return KM_FAILED; }
    if (!same) {
        if (ours) kr_remove(dev, st->id, g_there, g_size, copy);
        say(ours ? "The copy didn’t match, so it was thrown away. The book is still where it was."
            : noted() ? "An earlier copy in that folder isn’t complete. Delete that copy, then move this book again."
            : "Not moved. A different file with this name is already in that folder.");
        g_retry = ours;
        return KM_FAILED;
    }
    atomic_store(&g_state, KM_REMOVING);
    /* The Kindle must still have the copy, and it must be another file, before the original goes. */
    if (copy == id || ku_file(dev, st->id, g_there, g_size, copy) != copy || parent_of(dev, copy) != folder || parent_of(dev, id) != from) { say("The Kindle stopped answering before the move was done. The book is still where it was."); return KM_FAILED; }
    if (!kr_remove(dev, st->id, g_path, g_size, id)) { say("You can read this book now, but the old copy couldn’t be removed."); return KM_FAILED; }
    note(0);
    g_there_id = copy;
    g_there_added = (uint64_t)time(NULL);
    LIBMTP_file_t *f = LIBMTP_Get_Filemetadata(dev, copy);
    if (f) {
        if (f->modificationdate > 0) g_there_added = (uint64_t)f->modificationdate;
        LIBMTP_destroy_file_t(f);
    }
    LIBMTP_Clear_Errorstack(dev);
    return KM_DONE;
}

static void *worker(void *unused) {
    (void)unused;
    char temp[4096];
    int result = KM_FAILED, fd = mf_path(MF_DATA, "moving.tmp", temp, sizeof temp) ? open(temp, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600) : -1;
    if (fd < 0) say("Couldn’t save a working copy on this Mac, so nothing was moved.");
    else {
        LIBMTP_mtpdevice_t *dev = ku_open(g_error, sizeof g_error);
        if (dev) {
            result = move_open(dev, fd);
            LIBMTP_Release_Device(dev);
        }
        close(fd);
        unlink(temp);
    }
    atomic_store(&g_state, result);
    ku_give_back();
    return NULL;
}

static int take_text(char *out, size_t cap, const uint8_t *in, size_t len) {
    if (len >= cap || (len && memchr(in, 0, len))) return 0;
    if (len) memcpy(out, in, len);
    out[len] = 0;
    return 1;
}

/* Moves the book at `path`, of exactly `size` bytes, to `folder` ("documents/Kids"). The title,
 * author, series and number are kept for it. `first` is 1 for the first book of a run. Returns 0, changing nothing, while the Kindle is in use. */
uint32_t km_start(const uint8_t *path, size_t len, uint64_t size, const uint8_t *folder, size_t folder_len, const uint8_t *title, size_t title_len,
                  const uint8_t *author, size_t author_len, const uint8_t *series, size_t series_len, uint32_t number, uint32_t first) {
    if (!ku_take()) return 0;
    g_first = first != 0;
    g_error[0] = 0;
    g_retry = 1;
    g_id = 0;
    g_key = 0;
    g_size = size;
    g_number = number;
    atomic_store(&g_got, 0);
    int ok = len && take_text(g_path, sizeof g_path, path, len) && take_text(g_folder, sizeof g_folder, folder, folder_len);
    if (!take_text(g_title, sizeof g_title, title, title_len)) g_title[0] = 0;
    if (!take_text(g_author, sizeof g_author, author, author_len)) g_author[0] = 0;
    if (!take_text(g_series, sizeof g_series, series, series_len)) g_series[0] = 0;
    /* Only books, and only to documents or a folder in it. */
    ok = ok && size && ku_is_book(ku_name(g_path)) && is_shelf(g_folder) && !strpbrk(g_path, "\n\t")
        && (size_t)snprintf(g_there, sizeof g_there, "%s/%s", g_folder, ku_name(g_path)) < sizeof g_there;
    g_inside = ok && in_documents(g_path);
    KlList *l = kl_now();
    for (uint32_t i = 0; ok && i < l->count; i++)
        if (l->books[i].size == size && !strcmp(l->books[i].path, g_path)) { g_id = l->books[i].id; g_key = kl_key(&l->books[i]); }
    pthread_t t;
    if (ok) { atomic_store(&g_state, KM_COPYING); ok = !pthread_create(&t, NULL, worker, NULL); }
    if (ok) { pthread_detach(t); return 1; }
    say("This book can’t be moved.");
    g_retry = 0;
    atomic_store(&g_state, KM_FAILED);
    ku_give_back();
    return 1;
}

uint32_t km_state(void) { return (uint32_t)atomic_load(&g_state); }
/* Bytes read and compared so far: twice the book's size when done. */
uint64_t km_got(void) { return atomic_load(&g_got); }
uint32_t km_can_retry(void) { return (uint32_t)g_retry; }

/* After KM_DONE: puts the book in its new place on the list, with its cover and titles. Call
 * once, from the window's thread. */
uint32_t km_adopt(void) {
    int done = KM_DONE;
    if (!atomic_compare_exchange_strong(&g_state, &done, KM_IDLE)) return 0;
    kl_deleted(g_path, g_size);
    kl_sent(g_there, g_size, g_there_added, g_there_id);
    KlBook now = {g_there, g_size, g_there_added, g_there_id};
    if (g_key) kc_carry(g_key, kl_key(&now), g_title, g_author, g_series, g_number);
    return 1;
}

/* Why it failed, or why the book stays. */
uint64_t km_error(uint8_t *out, size_t cap) {
    int s = atomic_load(&g_state);
    if (s != KM_FAILED && s != KM_READ) return 0;
    size_t n = strlen(g_error);
    if (out && cap) memcpy(out, g_error, n < cap ? n : cap);
    return n;
}
