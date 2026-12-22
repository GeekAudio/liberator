// per-call cost oracle: nanoseconds per call for the kinds of calls an app makes into system libraries
#import <Foundation/Foundation.h>
#import <objc/message.h>
#import <mach/mach_time.h>
#import <string.h>
extern id objc_retain(id); extern void objc_release(id);
static double now(void) { static mach_timebase_info_data_t tb; if (!tb.denom) mach_timebase_info(&tb); return mach_absolute_time() * (double)tb.numer / tb.denom; }
@interface Own : NSObject @end
@implementation Own - (long)add:(long)a { return a + 1; } @end
static size_t (*volatile slen)(const char *) = strlen;
static int (*volatile snp)(char *, size_t, const char *, ...) = snprintf;
static __attribute__((noinline)) long own(long a) { return a + 1; }
static long (*volatile ownp)(long) = own;
int main(void) { @autoreleasepool {
    long N = 5000000, x = 0; double t; char buf[64];
    NSObject *o = [NSObject new]; Own *w = [Own new]; NSString *s = @"hello"; CFStringRef cs = CFSTR("abc");
    t = now(); for (long i = 0; i < N; i++) x += ownp(i);                              printf("%7.1f ns  own function through a pointer (no library)\n", (now() - t) / N);
    t = now(); for (long i = 0; i < N; i++) x += slen("abcdef");                       printf("%7.1f ns  strlen (plain C library call)\n", (now() - t) / N);
    t = now(); for (long i = 0; i < N; i++) x += (long)[o self];                       printf("%7.1f ns  objc message to a system method\n", (now() - t) / N);
    t = now(); for (long i = 0; i < N; i++) x += [w add:i];                            printf("%7.1f ns  objc message to the app's own method\n", (now() - t) / N);
    t = now(); for (long i = 0; i < N; i++) x += [s length];                           printf("%7.1f ns  -[NSString length]\n", (now() - t) / N);
    t = now(); for (long i = 0; i < N; i++) { CFRetain(cs); CFRelease(cs); }           printf("%7.1f ns  CFRetain + CFRelease pair\n", (now() - t) / N);
    t = now(); for (long i = 0; i < N; i++) { id q = objc_retain(o); objc_release(q); } printf("%7.1f ns  objc_retain + objc_release pair\n", (now() - t) / N);
    t = now(); for (long i = 0; i < N / 5; i++) { @autoreleasepool { x += [[NSNumber numberWithLong:i] longValue]; } } printf("%7.1f ns  autorelease pool + NSNumber round trip\n", (now() - t) / (N / 5));
    t = now(); for (long i = 0; i < N / 5; i++) x += snp(buf, sizeof buf, "%d-%s", (int)i, "abc"); printf("%7.1f ns  snprintf (variadic)\n", (now() - t) / (N / 5));
    t = now(); for (long i = 0; i < N / 5; i++) { void *p = malloc(48); free(p); }      printf("%7.1f ns  malloc + free pair\n", (now() - t) / (N / 5));
    return (int)(x & 1); } }
