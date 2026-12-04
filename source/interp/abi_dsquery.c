/* abi_dsquery.c - DesktopServices node queries that take a 24-byte struct by value as their sixth argument.
   arm64 passes a composite larger than 16 bytes as a pointer to a caller-made copy, in the next integer register
   (x5 here). x86-64 copies the struct itself into the caller's stack argument area. The generic door hands native code
   x5 in r9 and the guest's stack words as stack arguments, so native code read stack garbage as the struct and later
   called through it. Finder: opening a running Finder (a Dock click, `open -a Finder`) answers the reopen event with
   NodeCreateNewNodeQuery(..., &zeroed) and died with SIGBUS jumping into its own thread stack, exit 139 every time.
   Found by sweeping the 240 DesktopServicesPriv C functions Finder imports for a native prologue that takes the
   address of its incoming stack area (leaq 0x10(%rbp)): exactly these two, the known crash among them. Both keep
   five integer arguments in registers (the sixth register is unused) and copy 24 bytes from the struct. */
#include <stdint.h>
#include <string.h>
struct a2x_ds_24 { uint64_t w[3]; };
typedef void *(*a2x_ds_query_fn)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, struct a2x_ds_24);
static void a2x_ds_query(const char *name, a2x_ds_query_fn *f) {
    if (!*f) *f = (a2x_ds_query_fn)a2x_need(name);
    struct a2x_ds_24 s = {{0, 0, 0}};
    const void *p = (const void *)A2X_RX(5);
    if (p) memcpy(&s, p, sizeof s);
    void *r = (*f)(A2X_RX(0), A2X_RX(1), A2X_RX(2), A2X_RX(3), A2X_RX(4), s);
    A2X_RX(0) = (uint64_t)(uintptr_t)r;
}
void __arm2x86_abi_ds_NodeCreateNewNodeQuery(void) { static a2x_ds_query_fn f; a2x_ds_query("NodeCreateNewNodeQuery", &f); }
void __arm2x86_abi_ds_NodeCreateSemanticNodeQuery(void) { static a2x_ds_query_fn f; a2x_ds_query("NodeCreateSemanticNodeQuery", &f); }
