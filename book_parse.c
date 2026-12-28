#include "book_parse.h"
#include <ImageIO/ImageIO.h>
#include <ctype.h>
#include <libxml/parser.h>
#include <libxml/tree.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <zlib.h>

#define COVER_PIXELS 700
#define MAX_TEXT_PART (6u << 20)
#define MAX_IMAGE_PART (24u << 20)
#define MAX_DIRECTORY (16u << 20)

static uint32_t le16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }
static uint32_t be16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }
static uint32_t be32(const uint8_t *p) { return be16(p) << 16 | be16(p + 2); }

static int get(BpSource *s, uint64_t at, uint32_t len, uint8_t *out) {
    if (at > s->size || len > s->size - at) return 0;
    if (s->read(s->ctx, at, len, out)) return 1;
    s->broken = 1;
    return 0;
}

static uint8_t *part(BpSource *s, uint64_t at, uint32_t len) {
    uint8_t *b = malloc((size_t)len + 1);
    if (b && get(s, at, len, b)) { b[len] = 0; return b; }
    free(b);
    return NULL;
}

/* Copies text with runs of white space made into one space, never cutting a character. */
static void set_text(char *out, size_t cap, const char *in, size_t len) {
    size_t n = 0;
    for (size_t i = 0; i < len && in[i]; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c < 32 || c == 127) c = ' ';
        if (c == ' ' && (!n || out[n - 1] == ' ')) continue;
        if (n + 1 >= cap) { while (n && ((unsigned char)out[n - 1] & 0xC0) == 0x80) n--; if (n && (unsigned char)out[n - 1] >= 0xC0) n--; break; }
        out[n++] = (char)c;
    }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
    CFStringRef ok = CFStringCreateWithCString(NULL, out, kCFStringEncodingUTF8);
    if (ok) CFRelease(ok); else out[0] = 0;
}

static void add_author(char *out, size_t cap, const char *in, size_t len) {
    char one[256], turned[256];
    set_text(one, sizeof one, in, len);
    if (!strcasecmp(one, "unknown") || !strcasecmp(one, "null")) return;
    /* "Larkin, Daniel" is how libraries sort names, but "Carl Vance, Tom Reyes" is two people. */
    char *comma = strstr(one, ", "), *space = strchr(one, ' ');
    if (comma && (space == comma + 1 || !strchr(comma + 2, ' ')) && !strchr(comma + 2, ',') && strlen(comma + 2) > 1
        && strncasecmp(comma + 2, "inc", 3) && strncasecmp(comma + 2, "ltd", 3) && strncasecmp(comma + 2, "llc", 3) && strncasecmp(comma + 2, "jr", 2) && strcasecmp(comma + 2, "md")) {
        snprintf(turned, sizeof turned, "%s %.*s", comma + 2, (int)(comma - one), one);
        snprintf(one, sizeof one, "%s", turned);
    }
    size_t n = strlen(out);
    if (!*one || n + strlen(one) + 3 > cap) return;
    snprintf(out + n, cap - n, "%s%s", n ? ", " : "", one);
}

/* ---- Pictures ---- */

CGImageRef bp_image(const uint8_t *data, size_t len, int most) {
    CFDataRef d = CFDataCreateWithBytesNoCopy(NULL, data, (CFIndex)len, kCFAllocatorNull);
    CGImageSourceRef src = d ? CGImageSourceCreateWithData(d, NULL) : NULL;
    CGImageRef img = NULL;
    if (src) {
        CFNumberRef n = CFNumberCreate(NULL, kCFNumberIntType, &most);
        const void *k[] = {kCGImageSourceCreateThumbnailFromImageAlways, kCGImageSourceThumbnailMaxPixelSize, kCGImageSourceCreateThumbnailWithTransform, kCGImageSourceShouldCacheImmediately};
        const void *v[] = {kCFBooleanTrue, n, kCFBooleanTrue, kCFBooleanTrue};
        CFDictionaryRef o = CFDictionaryCreate(NULL, k, v, 4, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        img = CGImageSourceCreateThumbnailAtIndex(src, 0, o);
        CFRelease(o);
        CFRelease(n);
        CFRelease(src);
    }
    if (d) CFRelease(d);
    /* Icons and spacers are not covers. */
    if (img && (CGImageGetWidth(img) < 60 || CGImageGetHeight(img) < 60)) { CGImageRelease(img); img = NULL; }
    return img;
}

int bp_draw(CGImageRef img, uint32_t w, uint32_t h, uint8_t *rgba) {
    CGColorSpaceRef rgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c = CGBitmapContextCreate(rgba, w, h, 8, (size_t)w * 4, rgb, (uint32_t)kCGImageAlphaPremultipliedLast);
    uint8_t dot[4] = {0};
    CGContextRef one = CGBitmapContextCreate(dot, 1, 1, 8, 4, rgb, (uint32_t)kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(rgb);
    int ok = c && one && img;
    if (ok) {
        double iw = (double)CGImageGetWidth(img), ih = (double)CGImageGetHeight(img);
        double fill = fmax(w / iw, h / ih), fit = fmin(w / iw, h / ih), scale = fill;
        /* Cropping up to a fifth hides thin side bars; a wide picture is shown whole instead. */
        if (fill > fit * 1.25) scale = fit;
        CGContextSetInterpolationQuality(one, kCGInterpolationMedium);
        CGContextSetRGBFillColor(one, 1, 1, 1, 1);
        CGContextFillRect(one, CGRectMake(0, 0, 1, 1));
        CGContextDrawImage(one, CGRectMake(0, 0, 1, 1), img);
        CGContextSetRGBFillColor(c, dot[0] / 255.0 * .8, dot[1] / 255.0 * .8, dot[2] / 255.0 * .8, 1);
        CGContextFillRect(c, CGRectMake(0, 0, w, h));
        CGContextSetInterpolationQuality(c, kCGInterpolationHigh);
        CGContextDrawImage(c, CGRectMake((w - iw * scale) / 2, (h - ih * scale) / 2, iw * scale, ih * scale), img);
    }
    if (c) CGContextRelease(c);
    if (one) CGContextRelease(one);
    return ok;
}

/* ---- EPUB: a zip whose .opf file names the title and the cover ---- */

typedef struct { uint8_t *dir; uint32_t dir_len; } Zip;
typedef struct { uint32_t method, packed, plain, at; } Entry;

static int zip_open(BpSource *s, Zip *z) {
    uint32_t tail = s->size < 65558 ? (uint32_t)s->size : 65558;
    if (tail < 22) return 0;
    uint8_t *b = part(s, s->size - tail, tail);
    if (!b) return 0;
    int found = 0;
    for (uint32_t i = tail - 22 + 1; i-- && !found;) {
        if (le32(b + i) != 0x06054b50) continue;
        uint32_t len = le32(b + i + 12), at = le32(b + i + 16);
        uint64_t start = s->size - tail;
        if (!len || len > MAX_DIRECTORY || (uint64_t)at + len > start + i) continue;
        found = 1;
        z->dir_len = len;
        if (at >= start) { z->dir = malloc((size_t)len + 1); if (z->dir) memcpy(z->dir, b + (at - start), len); }
        else z->dir = part(s, at, len);
    }
    free(b);
    return found && z->dir;
}

/* Finds `name` (any case, since some makers are careless). `name` need not end in 0. */
static int zip_find(const Zip *z, const char *name, size_t len, Entry *e) {
    for (uint64_t i = 0; i + 46 <= z->dir_len && le32(z->dir + i) == 0x02014b50;) {
        const uint8_t *d = z->dir + i;
        uint32_t n = le16(d + 28);
        if (i + 46 + n > z->dir_len) return 0;
        if (n == len && !strncasecmp((const char *)d + 46, name, len)) {
            *e = (Entry){le16(d + 10), le32(d + 20), le32(d + 24), le32(d + 42)};
            return !(le16(d + 8) & 1); /* not encrypted */
        }
        i += 46ull + n + le16(d + 30) + le16(d + 32);
    }
    return 0;
}

static uint8_t *zip_read(BpSource *s, const Entry *e, uint32_t most, size_t *len) {
    uint8_t head[30];
    if (e->packed > most || e->plain > most || !e->plain || (e->method && e->method != 8)) return NULL;
    if (!get(s, e->at, 30, head) || le32(head) != 0x04034b50) return NULL;
    uint8_t *in = part(s, (uint64_t)e->at + 30 + le16(head + 26) + le16(head + 28), e->packed), *out = NULL;
    if (!in) return NULL;
    if (!e->method) { *len = e->packed; return in; }
    out = malloc((size_t)e->plain + 1);
    z_stream z = {.next_in = in, .avail_in = e->packed, .next_out = out, .avail_out = e->plain};
    if (out && inflateInit2(&z, -15) == Z_OK) {
        int r = inflate(&z, Z_FINISH);
        *len = z.total_out;
        out[*len] = 0;
        inflateEnd(&z);
        if (r != Z_STREAM_END && !*len) { free(out); out = NULL; }
    } else { free(out); out = NULL; }
    free(in);
    return out;
}

/* `href` seen in the file `base`, as a path in the zip: undoes "%20" and "../". */
static void resolve(char *out, size_t cap, const char *base, const char *href) {
    size_t n = 0;
    const char *slash = strrchr(base, '/');
    if (slash && *href != '/') { n = (size_t)(slash - base) + 1; if (n >= cap) n = 0; memcpy(out, base, n); }
    if (*href == '/') href++;
    while (*href && *href != '#' && n + 1 < cap) {
        if (!strncmp(href, "./", 2) && (!n || out[n - 1] == '/')) { href += 2; continue; }
        if (!strncmp(href, "../", 3) && (!n || out[n - 1] == '/')) {
            if (n) { n--; while (n && out[n - 1] != '/') n--; }
            href += 3;
            continue;
        }
        if (*href == '%' && isxdigit((unsigned char)href[1]) && isxdigit((unsigned char)href[2])) {
            char hex[3] = {href[1], href[2], 0};
            out[n++] = (char)strtol(hex, NULL, 16);
            href += 3;
        } else out[n++] = *href++;
    }
    out[n] = 0;
}

static xmlDocPtr xml(const uint8_t *b, size_t len) {
    return b ? xmlReadMemory((const char *)b, (int)len, NULL, NULL, XML_PARSE_RECOVER | XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING) : NULL;
}
static xmlNodePtr after(xmlNodePtr n, xmlNodePtr root) {
    if (n->children && n->type == XML_ELEMENT_NODE) return n->children;
    while (n != root && !n->next) n = n->parent;
    return n == root ? NULL : n->next;
}
static int is(xmlNodePtr n, const char *name) { return n->type == XML_ELEMENT_NODE && !strcasecmp((const char *)n->name, name); }
static int attr(xmlNodePtr n, const char *name, char *out, size_t cap) {
    out[0] = 0;
    for (xmlAttrPtr a = n->properties; a; a = a->next) {
        if (strcasecmp((const char *)a->name, name)) continue;
        xmlChar *v = xmlNodeGetContent((xmlNodePtr)a);
        if (v) snprintf(out, cap, "%s", (const char *)v);
        xmlFree(v);
        return *out != 0;
    }
    return 0;
}

static CGImageRef zip_image(BpSource *s, const Zip *z, const char *path) {
    Entry e;
    size_t len;
    if (!zip_find(z, path, strlen(path), &e)) return NULL;
    uint8_t *b = zip_read(s, &e, MAX_IMAGE_PART, &len);
    CGImageRef img = b ? bp_image(b, len, COVER_PIXELS) : NULL;
    free(b);
    return img;
}

/* The first picture on a page, which is how many books show their cover. */
static CGImageRef page_image(BpSource *s, const Zip *z, const char *path) {
    Entry e;
    size_t len;
    char href[1024], full[2048];
    if (!zip_find(z, path, strlen(path), &e)) return NULL;
    uint8_t *b = zip_read(s, &e, MAX_TEXT_PART, &len);
    xmlDocPtr doc = xml(b, len);
    CGImageRef img = NULL;
    xmlNodePtr root = doc ? xmlDocGetRootElement(doc) : NULL;
    for (xmlNodePtr n = root; n && !img; n = after(n, root)) {
        if (!(is(n, "img") && attr(n, "src", href, sizeof href)) && !(is(n, "image") && attr(n, "href", href, sizeof href))) continue;
        resolve(full, sizeof full, path, href);
        img = zip_image(s, z, full);
        break;
    }
    if (doc) xmlFreeDoc(doc);
    free(b);
    return img;
}

static void read_opf(BpSource *s, const Zip *z, const char *opf, xmlNodePtr root, BpBook *b) {
    char id[512], v[1024], w[1024], cover_id[512] = "", full[2048], first[512] = "", image[1024] = "", guess[1024] = "", page[1024] = "";
    for (xmlNodePtr n = root; n; n = after(n, root)) {
        if (n->type != XML_ELEMENT_NODE) continue;
        if (is(n, "title") || is(n, "creator")) {
            xmlChar *t = xmlNodeGetContent(n);
            if (t && is(n, "title") && !*b->title) set_text(b->title, sizeof b->title, (const char *)t, strlen((const char *)t));
            int author = !attr(n, "role", v, sizeof v) || !strcasecmp(v, "aut");
            if (t && is(n, "creator") && author) add_author(b->author, sizeof b->author, (const char *)t, strlen((const char *)t));
            xmlFree(t);
        } else if (is(n, "meta") && attr(n, "name", v, sizeof v) && attr(n, "content", w, sizeof w)) {
            if (!strcasecmp(v, "cover")) snprintf(cover_id, sizeof cover_id, "%.500s", w);
            if (!strcasecmp(v, "calibre:series")) set_text(b->series, sizeof b->series, w, strlen(w));
            if (!strcasecmp(v, "calibre:series_index")) { double d = strtod(w, NULL); b->number = d >= 1 && d < 100000 ? (uint32_t)d : 0; }
        } else if (is(n, "itemref") && !*first) attr(n, "idref", first, sizeof first);
        else if (is(n, "reference") && attr(n, "type", v, sizeof v) && !strcasecmp(v, "cover")) attr(n, "href", page, sizeof page);
    }
    for (xmlNodePtr n = root; n; n = after(n, root)) {
        if (!is(n, "item") || !attr(n, "href", v, sizeof v)) continue;
        attr(n, "id", id, sizeof id);
        attr(n, "media-type", w, sizeof w);
        int picture = !strncasecmp(w, "image/", 6) && !strcasestr(w, "svg");
        int chosen = *cover_id && (!strcmp(id, cover_id) || !strcmp(v, cover_id));
        attr(n, "properties", w, sizeof w);
        if (picture && (chosen || strstr(w, "cover-image"))) snprintf(image, sizeof image, "%s", v);
        else if (picture && !*guess && (strcasestr(id, "cover") || strcasestr(v, "cover"))) snprintf(guess, sizeof guess, "%s", v);
        else if (!picture && !*page && *first && !strcmp(id, first)) snprintf(page, sizeof page, "%s", v);
    }
    if (*image) { resolve(full, sizeof full, opf, image); b->cover = zip_image(s, z, full); }
    if (!b->cover && *guess) { resolve(full, sizeof full, opf, guess); b->cover = zip_image(s, z, full); }
    if (!b->cover && *page) { resolve(full, sizeof full, opf, page); b->cover = page_image(s, z, full); }
}

static void read_epub(BpSource *s, BpBook *b) {
    Zip z = {0};
    Entry e;
    size_t len = 0;
    char opf[1024] = "";
    if (!zip_open(s, &z)) { free(z.dir); return; }
    const char *box = "META-INF/container.xml";
    uint8_t *text = zip_find(&z, box, strlen(box), &e) ? zip_read(s, &e, MAX_TEXT_PART, &len) : NULL;
    xmlDocPtr doc = xml(text, len);
    xmlNodePtr root = doc ? xmlDocGetRootElement(doc) : NULL;
    for (xmlNodePtr n = root; n && !*opf; n = after(n, root)) if (is(n, "rootfile")) attr(n, "full-path", opf, sizeof opf);
    if (doc) xmlFreeDoc(doc);
    free(text);
    if (*opf && zip_find(&z, opf, strlen(opf), &e) && (text = zip_read(s, &e, MAX_TEXT_PART, &len))) {
        doc = xml(text, len);
        if (doc && (root = xmlDocGetRootElement(doc))) read_opf(s, &z, opf, root, b);
        if (doc) xmlFreeDoc(doc);
        free(text);
    }
    free(z.dir);
}

/* ---- AZW3, AZW, MOBI, PRC: numbered records; the first describes the book ---- */

static uint8_t *record(BpSource *s, const uint8_t *table, uint32_t count, uint32_t i, uint32_t most, uint32_t *len) {
    if (i >= count) return NULL;
    uint64_t at = be32(table + i * 8), end = i + 1 < count ? be32(table + (i + 1) * 8) : s->size;
    if (end <= at || end > s->size || end - at > most) return NULL;
    *len = (uint32_t)(end - at);
    return part(s, at, *len);
}

static void read_mobi(BpSource *s, BpBook *b) {
    uint8_t head[78];
    if (!get(s, 0, 78, head) || memcmp(head + 60, "BOOKMOBI", 8)) return;
    uint32_t count = be16(head + 76), len = 0, cover = UINT32_MAX;
    uint8_t *table = count ? part(s, 78, count * 8) : NULL;
    uint8_t *r = table ? record(s, table, count, 0, 1u << 20, &len) : NULL;
    if (r && len >= 132 && !memcmp(r + 16, "MOBI", 4)) {
        uint32_t first = be32(r + 108), at = 16 + be32(r + 20), utf8 = be32(r + 28) == 65001;
        uint32_t name = be32(r + 84), name_len = be32(r + 88);
        if (utf8 && name < len && name_len <= len - name) set_text(b->title, sizeof b->title, (char *)r + name, name_len);
        if ((be32(r + 128) & 0x40) && at < len && len - at >= 12 && !memcmp(r + at, "EXTH", 4)) {
            uint32_t n = be32(r + at + 8);
            at += 12;
            while (n-- && len - at >= 8) {
                uint32_t type = be32(r + at), size = be32(r + at + 4);
                if (size < 8 || size > len - at) break;
                const char *v = (char *)r + at + 8;
                if (type == 100 && utf8) add_author(b->author, sizeof b->author, v, size - 8);
                if (type == 503 && utf8) set_text(b->title, sizeof b->title, v, size - 8);
                if (type == 201 && size == 12) cover = be32(r + at + 8);
                at += size;
            }
        }
        uint32_t got = 0;
        uint8_t *img = first < count && cover < count ? record(s, table, count, first + cover, MAX_IMAGE_PART, &got) : NULL;
        if (img) b->cover = bp_image(img, got, COVER_PIXELS);
        free(img);
    }
    free(r);
    free(table);
}

/* ---- PDF: its first page, read piece by piece as it is drawn ---- */

#define PIECE (128u << 10)
#define PIECES 48
#define MAX_PDF_READ (48u << 20)
typedef struct { BpSource *s; uint8_t *data[PIECES]; uint64_t at[PIECES]; uint32_t used[PIECES], clock; uint64_t fetched; } Pieces;

static const uint8_t *piece(Pieces *p, uint64_t i, uint32_t *len) {
    uint32_t old = 0;
    *len = (uint32_t)(p->s->size - i * PIECE < PIECE ? p->s->size - i * PIECE : PIECE);
    for (uint32_t k = 0; k < PIECES; k++) {
        if (p->data[k] && p->at[k] == i) { p->used[k] = ++p->clock; return p->data[k]; }
        if (p->used[k] < p->used[old]) old = k;
    }
    /* A few PDFs need most of the file for one page: not worth it for a cover. */
    if (p->fetched > MAX_PDF_READ) return NULL;
    free(p->data[old]);
    p->data[old] = part(p->s, i * PIECE, *len);
    p->fetched += *len;
    p->at[old] = i;
    p->used[old] = ++p->clock;
    return p->data[old];
}

static size_t pdf_bytes(void *info, void *out, off_t at, size_t len) {
    Pieces *p = info;
    size_t done = 0;
    while (done < len && (uint64_t)at + done < p->s->size) {
        uint64_t pos = (uint64_t)at + done;
        uint32_t have;
        const uint8_t *d = piece(p, pos / PIECE, &have);
        if (!d) break;
        size_t skip = pos % PIECE, n = have - skip < len - done ? have - skip : len - done;
        memcpy((uint8_t *)out + done, d + skip, n);
        done += n;
    }
    return done;
}

static CGImageRef draw_page(CGPDFPageRef page) {
    if (!page) return NULL;
    CGRect box = CGPDFPageGetBoxRect(page, kCGPDFCropBox);
    int turned = abs(CGPDFPageGetRotationAngle(page)) % 180 == 90;
    double pw = turned ? box.size.height : box.size.width, ph = turned ? box.size.width : box.size.height;
    if (!(pw > 1 && ph > 1 && pw / ph < 8 && ph / pw < 8)) return NULL;
    double k = COVER_PIXELS / fmax(pw, ph);
    size_t w = (size_t)fmax(1, round(pw * k)), h = (size_t)fmax(1, round(ph * k));
    CGColorSpaceRef rgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c = CGBitmapContextCreate(NULL, w, h, 8, 0, rgb, (uint32_t)kCGImageAlphaNoneSkipLast);
    CGColorSpaceRelease(rgb);
    if (!c) return NULL;
    CGContextSetRGBFillColor(c, 1, 1, 1, 1);
    CGContextFillRect(c, CGRectMake(0, 0, w, h));
    CGContextScaleCTM(c, k, k);
    CGContextConcatCTM(c, CGPDFPageGetDrawingTransform(page, kCGPDFCropBox, CGRectMake(0, 0, pw, ph), 0, true));
    CGContextSetInterpolationQuality(c, kCGInterpolationHigh);
    CGContextDrawPDFPage(c, page);
    CGImageRef img = CGBitmapContextCreateImage(c);
    CGContextRelease(c);
    return img;
}

/* True when a page is one plain colour all over. */
static int blank(CGImageRef img) {
    enum { N = 48 };
    uint8_t px[N * N * 4];
    CGColorSpaceRef rgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c = CGBitmapContextCreate(px, N, N, 8, N * 4, rgb, (uint32_t)kCGImageAlphaNoneSkipLast);
    CGColorSpaceRelease(rgb);
    if (!c) return 0;
    CGContextDrawImage(c, CGRectMake(0, 0, N, N), img);
    CGContextRelease(c);
    int odd = 0;
    for (int i = 0; i < N * N; i++) for (int k = 0; k < 3; k++) if (abs(px[i * 4 + k] - px[k]) > 12) { odd++; break; }
    return odd < 5;
}

static void read_pdf(BpSource *s, BpBook *b) {
    Pieces *p = calloc(1, sizeof *p);
    if (!p) return;
    p->s = s;
    CGDataProviderDirectCallbacks calls = {.version = 0, .getBytesAtPosition = pdf_bytes};
    CGDataProviderRef from = CGDataProviderCreateDirect(p, (off_t)s->size, &calls);
    CGPDFDocumentRef doc = from ? CGPDFDocumentCreateWithProvider(from) : NULL;
    /* A blank first page is common, so look a little further for the cover. */
    size_t pages = doc && CGPDFDocumentIsUnlocked(doc) ? CGPDFDocumentGetNumberOfPages(doc) : 0;
    for (size_t i = 1; i <= pages && i <= 3 && !b->cover && !s->broken; i++) {
        CGImageRef img = draw_page(CGPDFDocumentGetPage(doc, i));
        if (img && !s->broken && p->fetched <= MAX_PDF_READ && !blank(img)) b->cover = img;
        else if (img) CGImageRelease(img);
    }
    if (doc) CGPDFDocumentRelease(doc);
    if (from) CGDataProviderRelease(from);
    for (int i = 0; i < PIECES; i++) free(p->data[i]);
    free(p);
}

void bp_read(const char *name, BpSource *src, BpBook *book) {
    memset(book, 0, sizeof *book);
    const char *dot = strrchr(name, '.');
    if (!dot) return;
    if (!strcasecmp(dot, ".epub")) read_epub(src, book);
    else if (!strcasecmp(dot, ".pdf")) read_pdf(src, book);
    else if (!strcasecmp(dot, ".azw3") || !strcasecmp(dot, ".azw") || !strcasecmp(dot, ".mobi") || !strcasecmp(dot, ".prc")) read_mobi(src, book);
}

int bp_is(const char *name, BpSource *src) {
    const char *dot = strrchr(name, '.');
    uint8_t head[1024];
    if (!dot || src->size < 68) return 0;
    uint32_t n = src->size < sizeof head ? (uint32_t)src->size : (uint32_t)sizeof head;
    if (!get(src, 0, n, head)) return 0;
    if (!strcasecmp(dot, ".epub")) {
        /* A zip whose directory names the file every EPUB has, and that file can be unpacked. */
        const char *box = "META-INF/container.xml";
        Zip z = {0};
        Entry e;
        size_t len = 0;
        uint8_t *text = le32(head) == 0x04034b50 && zip_open(src, &z) && zip_find(&z, box, strlen(box), &e) ? zip_read(src, &e, MAX_TEXT_PART, &len) : NULL;
        int yes = text && len;
        free(text);
        free(z.dir);
        return yes;
    }
    if (!strcasecmp(dot, ".pdf")) return memmem(head, n, "%PDF-", 5) != NULL;
    if (!strcasecmp(dot, ".mobi") || !strcasecmp(dot, ".azw3")) return !memcmp(head + 60, "BOOKMOBI", 8);
    if (!strcasecmp(dot, ".kfx")) return !memcmp(head, "CONT", 4);
    return 0;
}

static int read_file(void *ctx, uint64_t at, uint32_t len, uint8_t *out) { return pread(*(int *)ctx, out, len, (off_t)at) == (ssize_t)len; }

/* 1 when the Mac's file really is what its name says. Gives it a fixed date, so that sending it
 * again after a stop is known to be the same file. */
uint32_t bp_ready(const uint8_t *path, size_t len) {
    char p[4096];
    struct stat st;
    if (!len || len >= sizeof p || memchr(path, 0, len)) return 0;
    memcpy(p, path, len);
    p[len] = 0;
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    BpSource src = {.read = read_file, .ctx = &fd};
    uint32_t yes = 0;
    if (!fstat(fd, &st) && S_ISREG(st.st_mode)) {
        struct timeval then[2] = {{1000000000, 0}, {1000000000, 0}};
        src.size = (uint64_t)st.st_size;
        yes = bp_is(p, &src) && !utimes(p, then);
    }
    close(fd);
    return yes;
}
