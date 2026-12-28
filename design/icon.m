/* Draws the app icon. Usage: icon SIZE OUT.png */
#import <AppKit/AppKit.h>

static NSColor *rgb(unsigned c) { return [NSColor colorWithSRGBRed:((c >> 16) & 255) / 255.0 green:((c >> 8) & 255) / 255.0 blue:(c & 255) / 255.0 alpha:1]; }
static NSBezierPath *box(double x, double y, double w, double h, double r) { return [NSBezierPath bezierPathWithRoundedRect:NSMakeRect(x, y, w, h) xRadius:r yRadius:r]; }

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc < 3) return 1;
        int n = atoi(argv[1]);
        NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:n pixelsHigh:n bitsPerSample:8 samplesPerPixel:4
            hasAlpha:YES isPlanar:NO colorSpaceName:NSCalibratedRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
        NSGraphicsContext.currentContext = [NSGraphicsContext graphicsContextWithBitmapImageRep:rep];
        NSAffineTransform *t = [NSAffineTransform transform];
        [t scaleBy:n / 1024.0];
        [t concat];
        NSBezierPath *back = box(100, 100, 824, 824, 185);
        [[[NSGradient alloc] initWithStartingColor:rgb(0x2E343A) endingColor:rgb(0x15171A)] drawInBezierPath:back angle:-90];
        [NSGraphicsContext saveGraphicsState];
        NSShadow *s = [NSShadow new];
        s.shadowColor = [NSColor colorWithWhite:0 alpha:0.45]; s.shadowBlurRadius = 34 * n / 1024.0; s.shadowOffset = NSMakeSize(0, -14 * n / 1024.0);
        [s set];
        [rgb(0x474E55) setFill]; [box(296, 212, 432, 600, 44) fill];
        [NSGraphicsContext restoreGraphicsState];
        [rgb(0xF3EEE2) setFill]; [box(326, 268, 372, 514, 14) fill];
        /* A book dropping into the page. */
        [rgb(0xCFC7B4) setFill];
        [box(372, 318, 280, 22, 11) fill]; [box(372, 366, 280, 22, 11) fill];
        [rgb(0xF2C14E) setFill]; [rgb(0xC98F1B) setStroke];
        NSBezierPath *a = [NSBezierPath bezierPath];
        double cx = 512;
        [a moveToPoint:NSMakePoint(cx, 440)];
        [a lineToPoint:NSMakePoint(cx + 118, 568)]; [a lineToPoint:NSMakePoint(cx + 48, 568)];
        [a lineToPoint:NSMakePoint(cx + 48, 724)]; [a lineToPoint:NSMakePoint(cx - 48, 724)];
        [a lineToPoint:NSMakePoint(cx - 48, 568)]; [a lineToPoint:NSMakePoint(cx - 118, 568)];
        [a closePath];
        a.lineJoinStyle = NSLineJoinStyleRound; a.lineWidth = 14;
        [a stroke]; [a fill];
        [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:@(argv[2]) atomically:YES];
    }
    return 0;
}
