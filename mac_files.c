#include "mac_files.h"
#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int make_folders(char *path) {
    for (char *p = path + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        int bad = mkdir(path, 0755) && errno != EEXIST;
        *p = '/';
        if (bad) return 0;
    }
    return 1;
}

int mf_path(MfPlace place, const char *leaf, char *out, size_t cap) {
    static const char *const NORMAL[] = {"Library/Application Support/KindleDrop", "Library/Caches/KindleDrop", "KindleDrop/Deleted Books"};
    static const char *const OTHER[] = {"data", "covers", "deleted"};
    const char *other = getenv("KINDLEDROP_HOME"), *home = other;
    if (!home) { struct passwd *me = getpwuid(getuid()); home = me ? me->pw_dir : getenv("HOME"); }
    if (!home || !*home) return 0;
    int n = snprintf(out, cap, "%s/%s/%s", home, (other ? OTHER : NORMAL)[place], leaf);
    return n > 0 && (size_t)n < cap && make_folders(out);
}

int mf_fresh_in(const char *folder, const char *leaf, char *out, size_t cap) {
    const char *dot = strrchr(leaf, '.');
    int stem = dot && dot != leaf ? (int)(dot - leaf) : (int)strlen(leaf);
    for (int i = 1; i < 1000; i++) {
        struct stat st;
        int n = i == 1 ? snprintf(out, cap, "%s/%s", folder, leaf) : snprintf(out, cap, "%s/%.*s (%d)%s", folder, stem, leaf, i, leaf + stem);
        if (n < 0 || (size_t)n >= cap) return 0;
        if (lstat(out, &st) && errno == ENOENT) return 1;
    }
    return 0;
}

int mf_fresh_path(MfPlace place, const char *leaf, char *out, size_t cap) {
    char folder[4096];
    if (!mf_path(place, "", folder, sizeof folder)) return 0;
    folder[strlen(folder) - 1] = 0;
    return mf_fresh_in(folder, leaf, out, cap);
}

uint8_t *mf_read(const char *path, size_t max, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    struct stat st;
    uint8_t *out = NULL;
    if (!fstat(fileno(f), &st) && S_ISREG(st.st_mode) && (uint64_t)st.st_size <= max && (out = malloc((size_t)st.st_size + 1))) {
        *len = fread(out, 1, (size_t)st.st_size, f);
        out[*len] = 0;
        if (*len != (size_t)st.st_size) { free(out); out = NULL; }
    }
    fclose(f);
    return out;
}

int mf_write(const char *path, const void *data, size_t len) {
    char tmp[4200];
    if ((size_t)snprintf(tmp, sizeof tmp, "%s.new", path) >= sizeof tmp) return 0;
    FILE *f = fopen(tmp, "wb");
    if (!f) return 0;
    int ok = fwrite(data, 1, len, f) == len;
    ok = !fclose(f) && ok;
    if (ok && !rename(tmp, path)) return 1;
    unlink(tmp);
    return 0;
}
