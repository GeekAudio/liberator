// msidest_selftest.c - offline arms for msidest.h. Build: cc -O1 -Wall -I<port> msidest_selftest.c && ./a.out
// Exit 0 = every arm passed AND the old rule (the MADT's first entry only) failed the arms it must.
#include <stdio.h>
#include "msidest.h"

static int old_rule(int ownKnown, uint32_t own, int madtKnown, uint32_t madt, uint32_t *dest)
{
    (void)ownKnown; (void)own;
    if (madtKnown) { *dest = madt; return A2X_DEST_MADT; }
    return A2X_DEST_NONE;
}

typedef int (*rule_t)(int, uint32_t, int, uint32_t, uint32_t *);
struct arm { const char *name; int ownKnown; uint32_t own; int madtKnown; uint32_t madt; int want; uint32_t wantDest; int oldFails; };

static const struct arm arms[] = {
    { "the MADT's first entry is the boot processor: that id, by the MADT path (a working machine is unchanged)", 1, 0, 1, 0, A2X_DEST_MADT, 0, 0 },
    { "a MADT with processors only as x2APIC entries: the boot processor's own id, not no destination at all", 1, 0, 0, 0, A2X_DEST_OWN, 0, 1 },
    { "the MADT's first enabled entry is another processor: messages go to the one that runs this code", 1, 0x10, 1, 0x02, A2X_DEST_OWN, 0x10, 1 },
    { "the processor's own id cannot be read: the MADT's entry, as before", 0, 0, 1, 0x04, A2X_DEST_MADT, 0x04, 0 },
    { "an own id above 255 does not fit a message address: the MADT's entry, as before", 1, 0x1ff, 1, 0x04, A2X_DEST_MADT, 0x04, 0 },
    { "no usable id anywhere: no destination, and the caller refuses message addresses", 1, 0x1ff, 0, 0, A2X_DEST_NONE, 0xdead, 0 },
};

static int check(rule_t r, const struct arm *a)
{
    uint32_t d = 0xdead;
    int got = r(a->ownKnown, a->own, a->madtKnown, a->madt, &d);
    return got == a->want && d == a->wantDest;
}

int main(void)
{
    int bad = 0, n = (int)(sizeof arms / sizeof arms[0]);
    for (int i = 0; i < n; i++) {
        int ok = check(a2x_msi_dest, &arms[i]);
        printf("%s %s\n", ok ? "ok  " : "FAIL", arms[i].name);
        bad += !ok;
        if (arms[i].oldFails && check(old_rule, &arms[i])) { printf("FAIL control: the old rule passes \"%s\"\n", arms[i].name); bad++; }
    }
    printf("%s (%d arms)\n", bad ? "msidest selftest FAILED" : "msidest selftest passed", n);
    return bad ? 1 : 0;
}
