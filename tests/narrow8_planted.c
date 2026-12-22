/* Planted callees for the untyped door's 8-bit-return rule. Each planted callee returns junk above the byte, as x86-64
   may for bool/char/short results. The door rule under test is the real one (a64_native_return_is_u8 from vararg.c).
   Build and run (x86_64 is the arch that leaves junk; on an arm64 Mac it runs under Rosetta):
     clang -w -arch x86_64 -I source/interp -include source/interp/a2x_flavour.h tests/narrow8_planted.c \
           tests/narrow8_planted_stubs.c -o /tmp/np && arch -x86_64 /tmp/np
   tests/test_narrow8_planted.py does exactly this when clang is present. */
#include "../source/interp/vararg.c"
#include <stdio.h>
__attribute__((noinline)) static unsigned long planted_bool(void)  { volatile unsigned long r = 0xdeadbeefcafe0001ul; return r; }
__attribute__((noinline)) static unsigned long planted_char(void)  { volatile unsigned long r = 0x1122334455667f01ul; return r; }
__attribute__((noinline)) static unsigned long planted_full(void)  { volatile unsigned long r = 0x00007fff12345678ul; return r; }  /* a pointer */
static int fails;
static void expect(const char *arm, const char *name, unsigned long (*callee)(void), unsigned long want) {
    unsigned long r = callee();
    if (a64_native_return_is_u8(name)) r &= 0xff;          /* what the door does */
    int ok = r == want; if (!ok) fails++;
    printf("%s %s: %s -> %#lx (want %#lx)\n", ok ? "ok  " : "FAIL", arm, name, r, want);
}
int main(void) {
    expect("listed generated row (BOOL)", "_BUIsRunningTests", planted_bool, 0x01);
    expect("listed hand row, CheckSandbox", "SIPersistentIDStoreCheckSandboxForOIDs", planted_bool, 0x01);
    expect("listed hand row, CheckAccessAndScopes", "_SIPersistentIDStoreCheckAccessAndScopesForOIDs", planted_char, 0x01);
    expect("NEG: an unlisted full-width return is NOT narrowed", "SIPersistentIDStoreGetCredential", planted_full, 0x00007fff12345678ul);
    expect("NEG: an unlisted name is not narrowed", "NotARealSymbolAtAll", planted_bool, 0xdeadbeefcafe0001ul);
    return fails != 0;
}
