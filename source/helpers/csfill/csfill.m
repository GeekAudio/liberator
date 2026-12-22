// The Intel half of CoreSpotlight on macOS 27.2 lacks methods that the Intel half of the Spotlight daemon calls on
// CSSearchQueryContext (the first is -compiledRankingFactsConfiguration). A message to one of them raised an
// exception the daemon does not survive. Here a missing method on that class answers nil / does nothing, as a
// message to nil would, and each one is named once in the system log.
#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#import <os/log.h>
#import <dlfcn.h>
static id csfill_nil(id self, SEL _cmd) { return nil; }
static BOOL (*orig_resolve)(id, SEL, SEL);
static BOOL csfill_resolve(id cls, SEL _cmd, SEL sel)
{
    if (orig_resolve && orig_resolve(cls, _cmd, sel)) return YES;
    os_log_error(OS_LOG_DEFAULT, "csfill: %{public}s has no -%{public}s on this architecture; it answers nil", class_getName(cls), sel_getName(sel));
    return class_addMethod(cls, sel, (IMP)csfill_nil, "@@:");
}
__attribute__((constructor)) static void csfill_init(void)
{
    dlopen("/System/Library/Frameworks/CoreSpotlight.framework/CoreSpotlight", RTLD_NOW);
    Class c = objc_getClass("CSSearchQueryContext");
    if (!c) { os_log_error(OS_LOG_DEFAULT, "csfill: CSSearchQueryContext not found"); return; }
    Class meta = object_getClass(c); SEL r = @selector(resolveInstanceMethod:);
    Method m = class_getClassMethod(c, r);
    orig_resolve = (BOOL (*)(id, SEL, SEL))method_getImplementation(m);
    if (!class_addMethod(meta, r, (IMP)csfill_resolve, method_getTypeEncoding(m)))
        orig_resolve = (BOOL (*)(id, SEL, SEL))method_setImplementation(class_getInstanceMethod(meta, r), (IMP)csfill_resolve);
    os_log_error(OS_LOG_DEFAULT, "csfill: installed");
}
