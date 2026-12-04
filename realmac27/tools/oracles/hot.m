// hot <which> : spin one call kind for ~10 s so it can be sampled. 1 = -[NSString length], 2 = strlen, 3 = own method, 4 = system method
#import <Foundation/Foundation.h>
#import <string.h>
@interface Own : NSObject @end
@implementation Own - (long)add:(long)a { return a + 1; } @end
static size_t (*volatile slen)(const char *) = strlen;
int main(int c, char **v) { @autoreleasepool { int w = atoi(v[1]); long x = 0; NSString *s = @"hello"; Own *o = [Own new]; NSObject *n = [NSObject new];
    time_t e = time(0) + 10;
    while (time(0) < e) for (int i = 0; i < 100000; i++) { if (w == 1) x += [s length]; else if (w == 2) x += slen("abc"); else if (w == 3) x += [o add:i]; else x += (long)[n self]; }
    return (int)(x & 1); } }
