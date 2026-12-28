/* What Blood's window doesn't offer: files dropped from Finder, the Mac's light or dark setting,
 * and small remembered choices. */
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include "mac_files.h"
#include <stdint.h>

static NSMutableArray<NSString *> *g_dropped;
static uint32_t g_over;

/* The window hands drags to its delegate, which Blood owns, so these are added to its class. */
static NSDragOperation entered(id self, SEL cmd, id<NSDraggingInfo> info) {
    (void)self; (void)cmd;
    g_over = [[info draggingPasteboard] canReadObjectForClasses:@[NSURL.class] options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}];
    return g_over ? NSDragOperationCopy : NSDragOperationNone;
}
static NSDragOperation updated(id self, SEL cmd, id<NSDraggingInfo> info) { (void)self; (void)cmd; (void)info; return g_over ? NSDragOperationCopy : NSDragOperationNone; }
static void left(id self, SEL cmd, id info) { (void)self; (void)cmd; (void)info; g_over = 0; }
static BOOL dropped(id self, SEL cmd, id<NSDraggingInfo> info) {
    (void)self; (void)cmd;
    g_over = 0;
    NSArray<NSURL *> *urls = [[info draggingPasteboard] readObjectsForClasses:@[NSURL.class] options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}];
    for (NSURL *u in urls) if (u.path) [g_dropped addObject:u.path];
    return urls.count > 0;
}

/* Call once the window is open. Returns 1 when files can be dropped on it. */
uint32_t kw_accept_files(void) {
    g_dropped = [NSMutableArray new];
    for (NSWindow *w in NSApp.windows) {
        if (!w.delegate || !(w.styleMask & NSWindowStyleMaskTitled)) continue;
        Class c = [(NSObject *)w.delegate class];
        class_addMethod(c, @selector(draggingEntered:), (IMP)entered, "Q@:@");
        class_addMethod(c, @selector(draggingUpdated:), (IMP)updated, "Q@:@");
        class_addMethod(c, @selector(draggingExited:), (IMP)left, "v@:@");
        class_addMethod(c, @selector(performDragOperation:), (IMP)dropped, "B@:@");
        [w registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
        return 1;
    }
    return 0;
}

/* 1 while files are held over the window. */
uint32_t kw_over(void) { return g_over; }

static uint64_t copy_out(NSString *s, uint8_t *out, size_t cap) {
    NSData *d = [s dataUsingEncoding:NSUTF8StringEncoding];
    if (out && cap && d) memcpy(out, d.bytes, MIN(cap, d.length));
    return d.length;
}

/* The next dropped file, or 0 when there is none left. */
uint64_t kw_next_drop(uint8_t *out, size_t cap) {
    if (!g_dropped.count) return 0;
    uint64_t n = copy_out(g_dropped[0], out, cap);
    [g_dropped removeObjectAtIndex:0];
    return n;
}

uint32_t kw_light(void) {
    return [[NSApp.effectiveAppearance bestMatchFromAppearancesWithNames:@[NSAppearanceNameAqua, NSAppearanceNameDarkAqua]] isEqualToString:NSAppearanceNameAqua];
}

/* The keys held down now: 1 for Command, 2 for Shift. */
uint32_t kw_keys(void) {
    NSEventModifierFlags f = NSEvent.modifierFlags;
    return (f & NSEventModifierFlagCommand ? 1u : 0) | (f & NSEventModifierFlagShift ? 2u : 0);
}

/* Puts one file from Deleted Books in the Mac's Bin. Only from there, by its name alone. */
uint32_t kw_bin(const uint8_t *name, size_t len) {
    char leaf[1024], path[4096];
    if (!len || len >= sizeof leaf || memchr(name, 0, len) || memchr(name, '/', len) || name[0] == '.') return 0;
    memcpy(leaf, name, len);
    leaf[len] = 0;
    if (!mf_path(MF_DELETED, leaf, path, sizeof path)) return 0;
    NSString *p = [NSFileManager.defaultManager stringWithFileSystemRepresentation:path length:strlen(path)];
    BOOL folder = NO;
    if (![NSFileManager.defaultManager fileExistsAtPath:p isDirectory:&folder] || folder) return 0;
    return [NSFileManager.defaultManager trashItemAtURL:[NSURL fileURLWithPath:p] resultingItemURL:nil error:nil];
}

static NSUserDefaults *choices(void) { return [[NSUserDefaults alloc] initWithSuiteName:@"app.kindledrop"]; }
static NSString *text(const uint8_t *s, size_t n) { return [[NSString alloc] initWithBytes:s length:n encoding:NSUTF8StringEncoding] ?: @""; }
void kw_remember(const uint8_t *name, size_t n, const uint8_t *value, size_t m) { [choices() setObject:text(value, m) forKey:text(name, n)]; }
uint64_t kw_recall(const uint8_t *name, size_t n, uint8_t *out, size_t cap) { return copy_out([choices() stringForKey:text(name, n)] ?: @"", out, cap); }
