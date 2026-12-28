/* A pretend libmtp holding a pretend Kindle in memory. Included by the tests, so each test
 * program has its own. No real device is touched. */
#include "../kindle_list.h"
#include "../kindle_usb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

typedef struct { uint32_t id, parent; int dir; char name[600]; uint8_t *data; uint64_t size; } Obj;
static Obj objs[64];
static int nobj, sends, opens, releases, deletes, listings;
static int no_downloads, cut_send, corrupt, short_read, locked, list_error, slow, wont_delete, gone, fail_check, copies, wont_copy, cut_copy, corrupt_copy, folders_made;
static int gone_after; /* the Kindle is unplugged after this many deletes */
static uint32_t lose_id; /* this file disappears once it was read */
static uint64_t free_bytes;
static LIBMTP_mtpdevice_t device;
static LIBMTP_devicestorage_t storage;
static LIBMTP_error_t error;
static int has_error;

static void add(uint32_t id, uint32_t parent, int dir, const char *name, const char *data) {
    Obj *o = &objs[nobj++];
    *o = (Obj){.id = id, .parent = parent, .dir = dir, .size = data ? strlen(data) : 0};
    snprintf(o->name, sizeof o->name, "%s", name);
    if (data) { o->data = malloc(o->size + 1); memcpy(o->data, data, o->size); }
}
static void reset(void) {
    for (int i = 0; i < nobj; i++) free(objs[i].data);
    nobj = sends = no_downloads = cut_send = corrupt = short_read = locked = list_error = slow = has_error = deletes = listings = wont_delete = gone = fail_check = copies = wont_copy = cut_copy = corrupt_copy = folders_made = 0;
    gone_after = 0;
    lose_id = 0;
    free_bytes = 1ull << 30;
    add(1, LIBMTP_FILES_AND_FOLDERS_ROOT, 1, "documents", NULL);
    add(2, 1, 1, "Downloads", NULL);
    add(3, 2, 0, "Old Book.epub", "hello world");
    add(4, 2, 0, "Caf\xc3\xa9.epub", "coffee"); /* é as one character */
}

void LIBMTP_Init(void) {}
LIBMTP_error_number_t LIBMTP_Detect_Raw_Devices(LIBMTP_raw_device_t **raw, int *n) {
    *raw = calloc(1, sizeof **raw); (*raw)[0].device_entry.vendor_id = 0x1949; *n = 1;
    return LIBMTP_ERROR_NONE;
}
LIBMTP_mtpdevice_t *LIBMTP_Open_Raw_Device_Uncached(LIBMTP_raw_device_t *r) { (void)r; if (locked) return NULL; opens++; return &device; }
void LIBMTP_Release_Device(LIBMTP_mtpdevice_t *d) { (void)d; releases++; }
int LIBMTP_Get_Storage(LIBMTP_mtpdevice_t *d, int s) { (void)s; storage.id = 9; storage.MaxCapacity = 1ull << 34; storage.FreeSpaceInBytes = free_bytes; d->storage = &storage; return 0; }
void LIBMTP_Clear_Errorstack(LIBMTP_mtpdevice_t *d) { (void)d; has_error = 0; }
LIBMTP_error_t *LIBMTP_Get_Errorstack(LIBMTP_mtpdevice_t *d) { (void)d; return has_error ? &error : NULL; }
LIBMTP_file_t *LIBMTP_new_file_t(void) { return calloc(1, sizeof(LIBMTP_file_t)); }
void LIBMTP_destroy_file_t(LIBMTP_file_t *f) { free(f->filename); free(f); }
LIBMTP_file_t *LIBMTP_Get_Files_And_Folders(LIBMTP_mtpdevice_t *d, uint32_t st, uint32_t parent) {
    (void)d; (void)st; listings++;
    if (gone) { has_error = 1; return NULL; }
    if (list_error && parent == (list_error == 1 ? 2u : (uint32_t)list_error)) { has_error = 1; return NULL; }
    LIBMTP_file_t *head = NULL;
    for (int i = 0; i < nobj; i++) {
        if (objs[i].parent != parent || (no_downloads && objs[i].id == 2)) continue;
        LIBMTP_file_t *f = LIBMTP_new_file_t();
        f->item_id = objs[i].id; f->filename = strdup(objs[i].name); f->filesize = objs[i].size; f->parent_id = parent; f->modificationdate = 1700000000 + objs[i].id;
        f->filetype = objs[i].dir ? LIBMTP_FILETYPE_FOLDER : LIBMTP_FILETYPE_UNKNOWN;
        f->next = head; head = f;
    }
    return head;
}
int LIBMTP_Send_File_From_File_Descriptor(LIBMTP_mtpdevice_t *d, int fd, LIBMTP_file_t *f, LIBMTP_progressfunc_t cb, void const *data) {
    (void)d; sends++; if (gone) { has_error = 1; return -1; }
    Obj *o = &objs[nobj++];
    *o = (Obj){.id = 100 + (uint32_t)nobj, .parent = f->parent_id, .size = cut_send ? f->filesize / 2 : f->filesize, .data = calloc(1, f->filesize)};
    snprintf(o->name, sizeof o->name, "%s", f->filename);
    ssize_t n = read(fd, o->data, cut_send ? f->filesize / 2 : f->filesize);
    if (slow) usleep(200000);
    cb((uint64_t)n, f->filesize, data);
    if (cut_send) return -1;
    if (corrupt) o->data[f->filesize - 1] ^= 1;
    f->item_id = o->id;
    return 0;
}
int LIBMTP_Get_File_To_Handler(LIBMTP_mtpdevice_t *d, uint32_t id, MTPDataPutFunc put, void *priv, LIBMTP_progressfunc_t cb, void const *data) {
    (void)d; if (gone || fail_check) { has_error = 1; return -1; }
    for (int i = 0; i < nobj; i++) if (objs[i].id == id) {
        uint64_t end = objs[i].size - (short_read ? 1 : 0);
        for (uint64_t at = 0; at < end;) {
            uint32_t want = end - at < 40000 ? (uint32_t)(end - at) : 40000, took = 0;
            put(NULL, priv, want, objs[i].data + at, &took);
            at += took;
        }
        if (cb) cb(end, objs[i].size, data);
        return 0;
    }
    return -1;
}

LIBMTP_file_t *LIBMTP_Get_Filemetadata(LIBMTP_mtpdevice_t *d, uint32_t const id) {
    (void)d;
    if (gone) { has_error = 1; return NULL; }
    for (int i = 0; i < nobj; i++) if (objs[i].id == id) {
        LIBMTP_file_t *f = LIBMTP_new_file_t();
        f->item_id = id; f->filename = strdup(objs[i].name); f->filesize = objs[i].size; f->modificationdate = 1700000000 + id;
        f->parent_id = objs[i].parent == LIBMTP_FILES_AND_FOLDERS_ROOT ? 0 : objs[i].parent;
        f->filetype = objs[i].dir ? LIBMTP_FILETYPE_FOLDER : LIBMTP_FILETYPE_UNKNOWN;
        return f;
    }
    has_error = 1;
    return NULL;
}
int LIBMTP_Delete_Object(LIBMTP_mtpdevice_t *d, uint32_t id) {
    (void)d; deletes++;
    if (wont_delete) { has_error = 1; return -1; }
    for (int i = 0; i < nobj; i++) if (objs[i].id == id) { free(objs[i].data); objs[i] = objs[--nobj]; if (gone_after && deletes >= gone_after) gone = 1; return 0; }
    return -1;
}
int LIBMTP_GetPartialObject(LIBMTP_mtpdevice_t *d, uint32_t const id, uint64_t at, uint32_t most, unsigned char **out, unsigned int *n) {
    (void)d;
    if (gone) { has_error = 1; return -1; }
    for (int i = 0; i < nobj; i++) if (objs[i].id == id && at < objs[i].size) {
        *n = objs[i].size - at < most ? (unsigned)(objs[i].size - at) : most;
        *out = malloc(*n); memcpy(*out, objs[i].data + at, *n);
        return 0;
    }
    return -1;
}
int LIBMTP_Get_File_To_File_Descriptor(LIBMTP_mtpdevice_t *d, uint32_t const id, int const fd, LIBMTP_progressfunc_t const cb, void const *const data) {
    (void)d;
    if (gone) { has_error = 1; return -1; }
    for (int i = 0; i < nobj; i++) if (objs[i].id == id) {
        size_t n = objs[i].size - (short_read ? 1 : 0);
        if (write(fd, objs[i].data, n) != (ssize_t)n) return -1;
        if (cb) cb(n, objs[i].size, data);
        if (id == lose_id) { free(objs[i].data); objs[i] = objs[--nobj]; }
        return 0;
    }
    return -1;
}
int LIBMTP_Copy_Object(LIBMTP_mtpdevice_t *d, uint32_t id, uint32_t st, uint32_t parent) {
    (void)d; (void)st; copies++;
    if (gone || wont_copy) { has_error = 1; return -1; }
    for (int i = 0; i < nobj; i++) if (objs[i].id == id) {
        Obj *o = &objs[nobj++];
        *o = (Obj){.id = 200 + (uint32_t)copies, .parent = parent, .size = cut_copy ? objs[i].size / 2 : objs[i].size, .data = malloc(objs[i].size + 1)};
        snprintf(o->name, sizeof o->name, "%s", objs[i].name);
        memcpy(o->data, objs[i].data, o->size);
        if (corrupt_copy) o->data[o->size - 1] ^= 1;
        if (cut_copy) { has_error = 1; return -1; }
        return 0;
    }
    return -1;
}
uint32_t LIBMTP_Create_Folder(LIBMTP_mtpdevice_t *d, char *name, uint32_t parent, uint32_t st) {
    (void)d; (void)st; folders_made++;
    if (gone) { has_error = 1; return 0; }
    add(300 + (uint32_t)folders_made, parent, 1, name, NULL);
    return 300 + (uint32_t)folders_made;
}
char *LIBMTP_Get_Modelname(LIBMTP_mtpdevice_t *d) { (void)d; return strdup("Kindle Test"); }
static Obj *find_obj(const char *name) { for (int i = 0; i < nobj; i++) if (!strcmp(objs[i].name, name)) return &objs[i]; return NULL; }

static char dir[] = "/tmp/kindledrop-test-XXXXXX";
static int failures, checks;
/* Makes a file on the Mac. */
static const char *put_file(const char *name, const char *data, size_t n) {
    static char p[1024];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "wb"); fwrite(data, 1, n, f); fclose(f);
    return p;
}
static int start_tests(void) {
    if (!mkdtemp(dir)) return 0;
    setenv("KINDLEDROP_HOME", dir, 1);
    return 1;
}
