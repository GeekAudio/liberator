// glass test: a window whose left half is a behind-window material and whose right half redraws 5 times a second.
#import <Cocoa/Cocoa.h>
@interface Tick : NSView @property int n; @end
@implementation Tick
- (void)drawRect:(NSRect)r { [[NSColor colorWithCalibratedHue:(self.n % 10) / 10.0 saturation:0.5 brightness:0.9 alpha:1] setFill]; NSRectFill(self.bounds);
  [[NSString stringWithFormat:@"tick %d", self.n] drawAtPoint:NSMakePoint(20, 20) withAttributes:@{NSFontAttributeName: [NSFont systemFontOfSize:28]}]; }
@end
int main(int argc, char **argv) { @autoreleasepool {
    [NSApplication sharedApplication]; [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    NSWindow *w = [[NSWindow alloc] initWithContentRect:NSMakeRect(80, 500, 620, 380) styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskFullSizeContentView backing:NSBackingStoreBuffered defer:NO];
    w.title = @"glass test"; w.level = NSFloatingWindowLevel;
    w.opaque = NO; w.backgroundColor = [NSColor clearColor];
    NSGlassEffectView *v = [[NSGlassEffectView alloc] initWithFrame:NSMakeRect(10, 10, 280, 360)];
    v.cornerRadius = 18;
    NSView *cv = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 280, 360)];
    NSTextField *l = [NSTextField labelWithString:@"sidebar label"]; l.frame = NSMakeRect(20, 300, 200, 30); [cv addSubview:l];
    v.contentView = cv;
    Tick *t = [[Tick alloc] initWithFrame:NSMakeRect(300, 0, 320, 380)];
    [w.contentView addSubview:v]; [w.contentView addSubview:t];
    [w orderFrontRegardless];
    int secs = argc > 1 ? atoi(argv[1]) : 25; __block int n = 0;
    [NSTimer scheduledTimerWithTimeInterval:0.2 repeats:YES block:^(NSTimer *tm) { t.n = ++n; [t setNeedsDisplay:YES];
        if (argc > 2) l.stringValue = [NSString stringWithFormat:@"sidebar %d", n];
        if (n > secs * 5) [NSApp terminate:nil]; }];
    [NSApp run]; } return 0; }
