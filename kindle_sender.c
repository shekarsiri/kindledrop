/* Copies one book at a time to a folder on the Kindle.
 *
 * It opens the Mac's file read-only, refuses to reuse a name already on the Kindle, and after
 * copying reads the book back and compares every byte.
 *
 * Before copying it notes on the Mac which file it is about to send where. When a copy stops part
 * way, sending that same file again finds the note, checks that what is on the Kindle is exactly
 * the beginning of that file, removes it with kr_remove(), and copies it afresh. Anything else
 * with that name is left alone. */
#include "kindle_list.h"
#include "kindle_move.h"
#include "kindle_remove.h"
#include "kindle_usb.h"
#include "mac_files.h"
#include <CoreFoundation/CoreFoundation.h>
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum { KS_IDLE = 0, KS_COPYING = 1, KS_CHECKING = 2, KS_DONE = 3, KS_DUPLICATE = 4, KS_NAME_TAKEN = 5, KS_FAILED = 6 };
#define SPARE_BYTES (64ull << 20)
#define MAX_NAME_UNITS 250
#define MAX_NOTES 200

static atomic_int g_state = KS_IDLE;
static atomic_ullong g_sent, g_size;
static int g_retry; /* trying the same file again can help */
static int g_make;  /* make the folder when it is gone */
static char g_path[4096], g_folder[2048], g_name[1024], g_error[320];
static char g_there[3200]; /* where the finished book is on the Kindle */
static uint64_t g_there_size, g_there_added;
static uint32_t g_there_id;

static void say(const char *s) { snprintf(g_error, sizeof g_error, "%s", s); }

/* The Mac may store "é" as two characters and the Kindle as one: always compare and send the
 * one-character form. Characters the Kindle's file system refuses become "_". */
static CFMutableStringRef kindle_name(const char *path) {
    CFStringRef raw = CFStringCreateWithCString(NULL, ku_name(path), kCFStringEncodingUTF8);
    if (!raw) return NULL;
    CFMutableStringRef s = CFStringCreateMutableCopy(NULL, 0, raw);
    CFRelease(raw);
    if (!s) return NULL;
    CFStringNormalize(s, kCFStringNormalizationFormC);
    for (CFIndex i = 0; i < CFStringGetLength(s); i++) {
        UniChar c = CFStringGetCharacterAtIndex(s, i);
        if (c < 32 || c == 127 || (c < 128 && strchr("\\/:*?\"<>|", (int)c))) CFStringReplace(s, CFRangeMake(i, 1), CFSTR("_"));
    }
    return s;
}

static int same_name(CFStringRef a, const char *b_utf8) {
    CFMutableStringRef b = kindle_name(b_utf8);
    int same = b && CFStringCompare(a, b, kCFCompareCaseInsensitive) == kCFCompareEqualTo;
    if (b) CFRelease(b);
    return same;
}

static int on_progress(uint64_t const sent, uint64_t const total, void const *const data) {
    (void)total; (void)data;
    atomic_store(&g_sent, sent);
    return 0;
}

/* One line of unfinished.txt: where on the Kindle, then the Mac's file with its size and time. */
static int note_line(char *out, size_t cap, const char *there, const struct stat *st) {
    if (strpbrk(there, "\t\n") || strpbrk(g_path, "\t\n")) return 0;
    int n = snprintf(out, cap, "%s\t%s\t%" PRIu64 "\t%lld.%09ld", there, g_path, (uint64_t)st->st_size, (long long)st->st_mtimespec.tv_sec, st->st_mtimespec.tv_nsec);
    return n > 0 && (size_t)n < cap;
}

static char *read_notes(char *file, size_t cap) {
    size_t len;
    return mf_path(MF_DATA, "unfinished.txt", file, cap) ? (char *)mf_read(file, 4u << 20, &len) : NULL;
}

/* True when the last thing noted for `there` was sending this very file. */
static int noted(const char *there, const struct stat *st) {
    char file[4096], want[8000], *line;
    if (!note_line(want, sizeof want, there, st)) return 0;
    char *text = read_notes(file, sizeof file), *rest = text;
    int yes = 0;
    while (text && (line = strsep(&rest, "\n"))) if (!strcmp(line, want)) yes = 1;
    free(text);
    return yes;
}

/* Replaces the note for `there`: with this file when `st` is given, else with nothing. */
static void note(const char *there, const struct stat *st) {
    char file[4096], add[8000], *line, *out = NULL;
    size_t len = 0, n = strlen(there);
    char *text = read_notes(file, sizeof file), *rest = text;
    FILE *f = open_memstream(&out, &len);
    if (f) {
        int kept = 0;
        if (st && note_line(add, sizeof add, there, st)) fprintf(f, "%s\n", add);
        while (text && (line = strsep(&rest, "\n")))
            if (*line && kept < MAX_NOTES && (strncmp(line, there, n) || line[n] != '\t')) { fprintf(f, "%s\n", line); kept++; }
        fclose(f);
        if (mf_path(MF_DATA, "unfinished.txt", file, sizeof file)) mf_write(file, out, len);
        free(out);
    }
    free(text);
}

static int done(LIBMTP_mtpdevice_t *dev, uint32_t id, const char *there, uint64_t size) {
    note(there, NULL);
    snprintf(g_there, sizeof g_there, "%s", there);
    g_there_size = size;
    g_there_id = id;
    g_there_added = (uint64_t)time(NULL);
    LIBMTP_file_t *f = LIBMTP_Get_Filemetadata(dev, id);
    if (f) {
        if (f->modificationdate > 0) g_there_added = (uint64_t)f->modificationdate;
        LIBMTP_destroy_file_t(f);
    }
    LIBMTP_Clear_Errorstack(dev);
    return KS_DONE;
}

static int send_open(LIBMTP_mtpdevice_t *dev, int fd, const struct stat *st, CFStringRef name) {
    uint64_t size = (uint64_t)st->st_size;
    say("The Kindle stopped answering before anything was copied. Unlock it and try again.");
    LIBMTP_devicestorage_t *store = ku_storage(dev);
    if (!store) return KS_FAILED;
    uint32_t folder = g_make ? km_folder(dev, store->id, g_folder) : ku_folder(dev, store->id, g_folder);
    if (!folder) { snprintf(g_error, sizeof g_error, "Could not find the folder %.200s on the Kindle.", ku_name(g_folder)); return KS_FAILED; }
    if (store->FreeSpaceInBytes < size + SPARE_BYTES) { say("Not enough free space on the Kindle."); return KS_FAILED; }

    char utf8[1024], there[3200];
    if (!CFStringGetCString(name, utf8, sizeof utf8, kCFStringEncodingUTF8)) { say("This file name can’t be used on a Kindle."); return KS_FAILED; }
    snprintf(there, sizeof there, "%s/%s", g_folder, utf8);

    LIBMTP_Clear_Errorstack(dev);
    LIBMTP_file_t *f = LIBMTP_Get_Files_And_Folders(dev, store->id, folder);
    int clash = !f && LIBMTP_Get_Errorstack(dev) ? KS_FAILED : 0;
    uint32_t old_id = 0;
    uint64_t old_size = 0;
    while (f) {
        LIBMTP_file_t *next = f->next;
        if (f->filename && same_name(name, f->filename)) {
            clash = f->filesize == size ? KS_DUPLICATE : KS_NAME_TAKEN;
            old_id = !strcmp(f->filename, utf8) && f->filetype != LIBMTP_FILETYPE_FOLDER ? f->item_id : 0;
            old_size = f->filesize;
        }
        LIBMTP_destroy_file_t(f);
        f = next;
    }
    if (clash && clash != KS_FAILED && old_id && old_size <= size && noted(there, st)) {
        /* Our own earlier copy, if it holds exactly the beginning of this file. */
        atomic_store(&g_state, KS_CHECKING);
        LIBMTP_Clear_Errorstack(dev);
        if (kr_is_start_of(dev, old_id, old_size, fd)) {
            if (old_size == size) return done(dev, old_id, there, size);
            if (!kr_remove(dev, store->id, there, old_size, old_id)) { say("Could not remove the incomplete copy from the Kindle."); return KS_FAILED; }
            clash = 0;
        } else if (LIBMTP_Get_Errorstack(dev)) return KS_FAILED;
        atomic_store(&g_state, KS_COPYING);
    }
    if (clash) return clash;
    LIBMTP_file_t *out = LIBMTP_new_file_t();
    if (!out || !(out->filename = strdup(utf8))) { if (out) LIBMTP_destroy_file_t(out); say("Out of memory."); return KS_FAILED; }
    out->filesize = size;
    out->parent_id = folder;
    out->storage_id = store->id;
    out->filetype = LIBMTP_FILETYPE_UNKNOWN;
    out->modificationdate = time(NULL);
    note(there, st);
    int bad = LIBMTP_Send_File_From_File_Descriptor(dev, fd, out, on_progress, NULL);
    uint32_t id = out->item_id;
    LIBMTP_destroy_file_t(out);
    if (bad || !id) { say("Copying stopped part way. Trying again first removes the incomplete copy."); return KS_FAILED; }

    atomic_store(&g_state, KS_CHECKING);
    KuCompare c = {fd, 0, 0};
    struct stat now;
    bad = LIBMTP_Get_File_To_Handler(dev, id, ku_compare_chunk, &c, NULL, NULL);
    if (bad) { say("Copied, but the Kindle stopped answering before it could be checked."); return KS_FAILED; }
    if (c.differs || c.at != size || fstat(fd, &now) || now.st_size != st->st_size) {
        say("The copy on the Kindle doesn’t match your file. Delete that copy, then send it again.");
        g_retry = 0;
        return KS_FAILED;
    }
    return done(dev, id, there, size);
}

static int send_book(void) {
    struct stat st;
    int fd = open(g_path, O_RDONLY | O_CLOEXEC), result = KS_FAILED;
    CFMutableStringRef name = kindle_name(*g_name ? g_name : g_path);
    if (fd < 0 || fstat(fd, &st)) say("Could not open this file on your Mac.");
    else if (S_ISDIR(st.st_mode)) say("This is a folder. Send the books inside it instead.");
    else if (!S_ISREG(st.st_mode) || st.st_size <= 0) say("This file is empty.");
    else if (st.st_size >= 0xFFFFFFFFll) say("This file is too large for a Kindle.");
    else if (!name || !ku_is_book(*g_name ? g_name : ku_name(g_path))) say("This isn’t a kind of book a Kindle can use.");
    else if (CFStringGetLength(name) > MAX_NAME_UNITS) say("This file name is too long for a Kindle.");
    else {
        atomic_store(&g_size, (unsigned long long)st.st_size);
        g_retry = 1;
        LIBMTP_mtpdevice_t *dev = ku_open(g_error, sizeof g_error);
        if (dev) {
            result = send_open(dev, fd, &st, name);
            LIBMTP_Release_Device(dev);
        }
    }
    if (name) CFRelease(name);
    if (fd >= 0) close(fd);
    return result;
}

static void *worker(void *unused) {
    (void)unused;
    int result = send_book();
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

/* Starts copying the file at `path` into `folder` ("documents/Downloads"), under `name`, or under
 * its own name when that is empty. `make` is 1 to make the folder when it is gone. Returns 0, changing nothing, while the Kindle is in use. */
uint32_t ks_start(const uint8_t *path, size_t len, const uint8_t *folder, size_t folder_len, const uint8_t *name, size_t name_len, uint32_t make) {
    if (!ku_take()) return 0;
    g_error[0] = 0;
    g_retry = 0;
    g_make = make != 0;
    atomic_store(&g_sent, 0);
    atomic_store(&g_size, 0);
    pthread_t t;
    int bad = !len || !folder_len || !take_text(g_path, sizeof g_path, path, len) || !take_text(g_folder, sizeof g_folder, folder, folder_len)
        || !take_text(g_name, sizeof g_name, name, name_len);
    if (!bad) {
        atomic_store(&g_state, KS_COPYING);
        bad = pthread_create(&t, NULL, worker, NULL);
    }
    if (bad) {
        say("Could not start copying this file.");
        atomic_store(&g_state, KS_FAILED);
        ku_give_back();
        return 1;
    }
    pthread_detach(t);
    return 1;
}

uint32_t ks_state(void) { return (uint32_t)atomic_load(&g_state); }
uint64_t ks_sent(void) { return atomic_load(&g_sent); }
uint32_t ks_can_retry(void) { return atomic_load(&g_state) == KS_FAILED && g_retry; }

/* After KS_DONE: puts the book on the list. Call once, from the window's thread. */
uint32_t ks_adopt(void) {
    int ready = KS_DONE;
    if (!atomic_compare_exchange_strong(&g_state, &ready, KS_IDLE)) return 0;
    kl_sent(g_there, g_there_size, g_there_added, g_there_id);
    return 1;
}

/* Returns once nothing is using the Kindle, so quitting never cuts a book in half or leaves
 * the Kindle held by a read that was dropped. */
uint32_t ks_finish(void) {
    while (!ku_take()) usleep(50000);
    ku_give_back();
    return 1;
}

/* The size of a file on the Mac, or 0. */
uint64_t ks_file_size(const uint8_t *path, size_t len) {
    char p[4096];
    struct stat st;
    if (!len || len >= sizeof p) return 0;
    memcpy(p, path, len);
    p[len] = 0;
    return stat(p, &st) || !S_ISREG(st.st_mode) ? 0 : (uint64_t)st.st_size;
}

uint64_t ks_error(uint8_t *out, size_t cap) {
    int s = atomic_load(&g_state);
    if (s == KS_COPYING || s == KS_CHECKING) return 0;
    size_t n = strlen(g_error);
    if (out && cap) memcpy(out, g_error, n < cap ? n : cap);
    return n;
}
