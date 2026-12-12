/* Exercise the real two by-value bridges with a local provider. The test never
   opens an index. Each worker uses Spotlight's own thread initializer. */
#include <assert.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef unsigned long Word;
typedef struct { int (*run)(int); } Opaque;
typedef struct {
    int (*open_fn)(const char *, int, ...);
    int (*unlink_fn)(const char *);
    int (*rename_fn)(const char *, const char *);
} Callbacks;
_Static_assert(sizeof(Callbacks) == 24, "file callback ABI");

#ifdef NATIVE_INDEX_PROVIDER
#include <dlfcn.h>
#include <mach/mach.h>
#include <pthread.h>

static unsigned count_tokens(ipc_info_object_type_t kind) {
    mach_port_name_array_t names;
    mach_port_type_array_t types;
    mach_msg_type_number_t n, nt;
    mach_port_t self = mach_task_self();
    assert(!mach_port_names(self, &names, &n, &types, &nt) && n == nt);
    unsigned count = 0;
    for (unsigned i = 0; i < n; i++) {
        if (!(types[i] & MACH_PORT_TYPE_SEND)) continue;
        ipc_info_object_type_t k;
        mach_vm_address_t addr;
        if (!mach_port_kobject(self, names[i], &k, &addr) && k == kind) count++;
    }
    vm_deallocate(self, (vm_address_t)names, n * sizeof(*names));
    vm_deallocate(self, (vm_address_t)types, nt * sizeof(*types));
    return count;
}
static Callbacks saved[2];
static void (*initialize_worker)(void);
static _Atomic unsigned bad, mode_errors;
static int late_registration;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ready = PTHREAD_COND_INITIALIZER;
enum { WORKERS = 16 };
static unsigned arrived;
/* SIGetMaxTransactionID starts by calling makeThreadId even on a previously
   active worker. Exercise that initialization without a real index handle. */
int SIGetMaxTransactionID(Word value) {
    assert(value == 123);
    initialize_worker();
    return 42;
}
static const Opaque *opaque;
static void *worker(void *arg) {
    unsigned i = *(unsigned *)arg;
    Callbacks f = saved[i % 2];
    int first = i % 3;
    if (!late_registration) initialize_worker();
    /* Force cold-start contention before the first guest entry. */
    pthread_mutex_lock(&lock);
    if (++arrived == WORKERS) pthread_cond_broadcast(&ready);
    else while (arrived < WORKERS) pthread_cond_wait(&ready, &lock);
    pthread_mutex_unlock(&lock);
    /* Any member can be the first native-to-guest call on a new worker. */
    if (first == 1 && f.unlink_fn("c") != 11) bad++;
    if (first == 2 && f.rename_fn("d", "e") != 12) bad++;
    if (f.open_fn("a", O_RDONLY) != 9) bad++;
    if (f.open_fn("b", O_CREAT | O_RDWR, 0641) != 0641) mode_errors++;
    if (first != 1 && f.unlink_fn("c") != 11) bad++;
    if (first != 2 && f.rename_fn("d", "e") != 12) bad++;
    /* The provider can call another function held in an opaque context
       after a bridged entry. A2X first sees its address at fault time. */
    if (opaque && opaque->run(17) != 18) bad++;
    return NULL;
}
int SIOpenIndex(Word a, Word b, Word c, Word d, Word e, Word f, Callbacks cb, Word g, Word h, Word i) {
    assert(a==1 && b==2 && c==3 && d==4 && e==5 && f==6 && g==7 && h==8 && i==9);
    saved[0] = cb;
    return 31;
}
int SICreateNewIndex(Word a, Word b, Word c, Word d, Word e, Callbacks cb, Word f, Word g, Word h) {
    assert(a==1 && b==2 && c==3 && d==4 && e==5 && f==6 && g==7 && h==8);
    saved[1] = cb;
    return 32;
}
int RunIndexCallbacks(const Opaque *ctx, int late) {
    late_registration = late;
    opaque = ctx;
    assert(!memcmp(saved, saved + 1, sizeof(Callbacks)));
    void *si = dlopen("/System/Library/PrivateFrameworks/SpotlightIndex.framework/SpotlightIndex",
                      RTLD_LAZY | RTLD_LOCAL);
    assert(si);
    initialize_worker = dlsym(si, "makeThreadId");
    assert(initialize_worker);
    /* Classify this process's own send rights without hardcoding an XNU type number. */
    mach_port_t self = mach_task_self();
    task_id_token_t token;
    ipc_info_object_type_t kind;
    mach_vm_address_t addr;
    assert(!task_create_identity_token(self, &token));
    assert(!mach_port_kobject(self, token, &kind, &addr) && kind);
    assert(!mach_port_deallocate(self, token));
    unsigned start = count_tokens(kind);
    pthread_t threads[WORKERS];
    unsigned indices[WORKERS];
    arrived = 0;
    for (unsigned i = 0; i < WORKERS; ++i) {
        indices[i] = i;
        assert(!pthread_create(&threads[i], NULL, worker, &indices[i]));
    }
    for (int i = 0; i < WORKERS; ++i) assert(!pthread_join(threads[i], NULL));
    unsigned end = count_tokens(kind);
    printf("workers=%d opaque=%d late=%d errors=%u mode_errors=%u tokens_before=%u tokens_after=%u\n",
           WORKERS, !!opaque, late, bad, mode_errors, start, end);
    return bad || mode_errors || start != end;
}
#else
extern int SIOpenIndex(Word, Word, Word, Word, Word, Word, Callbacks, Word, Word, Word);
extern int SICreateNewIndex(Word, Word, Word, Word, Word, Callbacks, Word, Word, Word);
extern int RunIndexCallbacks(const Opaque *, int);
extern int SIGetMaxTransactionID(Word);
static int late_registration;
static int next(int v) { return v + 1; }
static int test_open(const char *name, int flags, ...) {
    if (late_registration && SIGetMaxTransactionID(123) != 42) return -1;
    if (!(flags & O_CREAT)) return *name == 'a' ? 9 : -1;
    va_list args;
    va_start(args, flags);
    int mode = va_arg(args, int);
    va_end(args);
    return *name == 'b' ? mode : -1;
}
static int test_unlink(const char *path) { return *path == 'c' ? 11 : -1; }
static int test_rename(const char *from, const char *to) { return *from == 'd' && *to == 'e' ? 12 : -1; }
int main(void) {
    const Callbacks f = {test_open, test_unlink, test_rename};
    assert(SIOpenIndex(1,2,3,4,5,6,f,7,8,9) == 31);
    assert(SICreateNewIndex(1,2,3,4,5,f,6,7,8) == 32);
    const Opaque ctx = { next };
    if (RunIndexCallbacks(&ctx, 0) || RunIndexCallbacks(NULL, 0)) return 1;
    late_registration = 1;
    if (RunIndexCallbacks(&ctx, 1)) return 1;
    puts("PASS: Spotlight file callbacks preserve variadic mode and leave no task identity tokens");
}
#endif
