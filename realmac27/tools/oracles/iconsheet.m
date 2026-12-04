// icon <out.png> <app path>...: ask the system for each app's icon and write them side by side at 128 px
#import <AppKit/AppKit.h>
int main(int c, char **v) { @autoreleasepool {
    int n = c - 2; NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:128 * n pixelsHigh:128 bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
    NSGraphicsContext *g = [NSGraphicsContext graphicsContextWithBitmapImageRep:rep]; [NSGraphicsContext setCurrentContext:g];
    [[NSColor colorWithWhite:0.5 alpha:1] set]; NSRectFill(NSMakeRect(0, 0, 128 * n, 128));
    for (int i = 0; i < n; i++) { NSImage *im = [[NSWorkspace sharedWorkspace] iconForFile:[NSString stringWithUTF8String:v[i + 2]]];
        [im drawInRect:NSMakeRect(128 * i + 8, 8, 112, 112) fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1]; }
    [g flushGraphics];
    [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:[NSString stringWithUTF8String:v[1]] atomically:YES];
    return 0; } }
