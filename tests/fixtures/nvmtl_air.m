// Run only with the two pinned images verified in test_nvmtl_air.py.
// Each image runs in a separate test process with its own Objective-C classes.
#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#import <dispatch/dispatch.h>
#import <dlfcn.h>
#include <assert.h>
static Class cls;
static uint32_t (*gl)(id);
static NSDictionary *(*names)(id);
static const void *key;
static id fn(NSString *stage, NSString *air) {
    id f = [cls new];
    [f setValue:@"test" forKey:@"fname"];
    [f setValue:stage forKey:@"stage"];
    [f setValue:air forKey:@"air"];
    return f;
}
static id iv(id f, const char *name) { return object_getIvar(f, class_getInstanceVariable(cls, name)); }
static void cached(id f, NSString *arg, int slot, NSString *access, int space, NSString *rights) {
    NSString *index = [NSString stringWithFormat:@"buffer:%d", slot];
    [f setValue:@{@"args" : @{index : arg}, @"access" : @{index : access}} forKey:@"airNames"];
    [f setValue:@{
        @"bindings" : @[
            @{@"kind" : @"Buffer",
              @"metal_index" : @(slot),
              @"address_space" : @(space),
              @"access" : rights}
        ]
    }
         forKey:@"refl"];
}
int main(int argc, char **argv) {
    @autoreleasepool {
        assert(NSLiteralSearch == 2 && OBJC_ASSOCIATION_RETAIN_NONATOMIC == 1);
        assert(argc == 3);
        BOOL quick = atoi(argv[2]);
        void *h = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
        if (!h) {
            fprintf(stderr, "%s\n", dlerror());
            return 3;
        }
        cls = NSClassFromString(@"NVMTLFunction");
        assert(cls);
        names = dlsym(h, "nvmtl_air_names");
        Dl_info di;
        assert(dladdr(names, &di));
        assert((char *)names - (char *)di.dli_fbase == 0x4c360);
        // The index and its associated-object key are local to this exact build.
        BOOL (*readsTable)(NSString *) = dlsym(h, "nvmtl_air_reads_function_table");
        assert(readsTable);
        NSArray *forms = @[
            @"@air.get_function_pointer_visible_function_table", @"@air.get_size_visible_function_table",
            @"@air.is_null_visible_function_table", @"@air.get_null_intersection_function_table",
            @"@air.set_buffer_intersection_function_table", @"@air.set_intersection_function_table",
            @"!\"air.visible_function_table\"", @"!\"air.intersection_function_table\""
        ];
        assert(!readsTable(nil) && !readsTable(@"") && !readsTable(@"_function_table"));
        assert(!readsTable(@"@air.get_size_visible_function_tabl"));
        for (NSString *form in forms) {
            assert(readsTable(form));
            assert(readsTable([NSString stringWithFormat:@"a%C%@\n", (unichar)0, form]));
        }
        gl = (void *)((char *)di.dli_fbase + 0x20830);
        key = (char *)di.dli_fbase + 0x3c9408;
        assert(gl(nil) == UINT32_MAX && gl(@"bad") == UINT32_MAX);
        for (NSString *stage in @[ @"vertex", @"fragment" ]) {
            NSString *arg = [stage isEqual:@"vertex"] ? @"vs_uniform_buffer" : @"fs_uniform_buffer";
            id f = fn(stage, nil);
            assert(gl(f) == UINT32_MAX);
            objc_setAssociatedObject(f, key, @9, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
            assert(gl(f) == 9);
            f = fn(stage, @"");
            cached(f, arg, 4, @"read", 2, @"ReadOnly");
            assert(gl(f) == UINT32_MAX);
            // Existing metadata can come from a source function with a different body.
            f = fn(stage, @"unrelated");
            cached(f, arg, 4, @"read", 2, @"ReadOnly");
            assert(gl(f) == 4);
            assert(gl(f) == 4);
            f = fn(stage, arg);
            cached(f, arg, 31, @"read", 2, @"ReadOnly");
            assert(gl(f) == 31);
            f = fn(stage, arg);
            cached(f, arg, 32, @"read", 2, @"ReadOnly");
            assert(gl(f) == UINT32_MAX);
            f = fn(stage, arg);
            cached(f, arg, 2, @"write", 2, @"ReadOnly");
            assert(gl(f) == UINT32_MAX);
            f = fn(stage, arg);
            cached(f, arg, 2, @"read", 1, @"ReadOnly");
            assert(gl(f) == UINT32_MAX);
            f = fn(stage, arg);
            cached(f, arg, 2, @"read", 2, @"ReadWrite");
            assert(gl(f) == UINT32_MAX);
            // A UTF-8 C string would truncate this match after the embedded NUL.
            f = fn(stage, [NSString stringWithFormat:@"\u6d4b%C\n%@", (unichar)0, arg]);
            assert(gl(f) == UINT32_MAX);
            assert(iv(f, "_airNames"));
            assert(!objc_getAssociatedObject(f, key));
            f = fn(stage, @"%0 = mul i32 %1, 1\n");
            assert(gl(f) == UINT32_MAX);
            assert(!!iv(f, "_airNames") == !quick);
            assert(!!objc_getAssociatedObject(f, key) == quick);
            // A negative GL lookup must not suppress unrelated reflection.
            assert(gl(f) == UINT32_MAX);
            assert(names(f));
            assert(gl(f) == UINT32_MAX);
            assert(iv(f, "_airNames"));
            f = fn(stage, @"\u6d4b plain");
            dispatch_apply(2048, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^(size_t i) {
              @autoreleasepool {
                  assert(gl(f) == UINT32_MAX);
              }
            });
            assert(!!iv(f, "_airNames") == !quick);
            f = fn(stage, arg);
            cached(f, arg, 3, @"read", 2, @"ReadOnly");
            dispatch_apply(2048, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^(size_t i) {
              @autoreleasepool {
                  assert(gl(f) == 3);
              }
            });
        }
        id z = fn(@"kernel", @"vs_uniform_buffer");
        assert(gl(z) == UINT32_MAX && !iv(z, "_airNames"));
        puts("PASS inheritance, nil, empty, stage, qualified matches, access, bounds, UTF-16, delayed "
             "reflection and 8192 concurrent calls");
        return 0;
    }
}
