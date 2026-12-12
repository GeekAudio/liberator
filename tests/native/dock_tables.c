/* On x86_64 macOS, from source/interp:
   clang -O2 -DA2X_SLOTS=1 -include a2x_flavour.h -Wl,-dead_strip ../../tests/native/dock_tables.c a64_all.c a64slot.c -o dock_tables
   ./dock_tables */
#include "../../source/interp/a64slot.h"
#include "../../source/interp/dock_tables.h"
#include <assert.h>
#include <sys/mman.h>
#include <unistd.h>

unsigned char *a2x_pg_sealed;
unsigned long a2x_alias_delta;
static unsigned long table;
static int32_t offsets[] = { 24, -16, INT32_MIN };
static unsigned reads;

static const void *view(unsigned long a) {
    reads++;
    if (a - table < sizeof offsets) return (char *)offsets + (a - table);
    return (const void *)a;
}

static const uint32_t code[] = {
    0xb8b07a30,  /* ldrsw x16, [x17, x16, lsl #2] */
    0xd4200000,  /* brk #0 */
};

static void load(int slots, uintptr_t base, unsigned index, int32_t expected) {
    a64 s = {0};
    s.pc = (uintptr_t)code;
    s.x[17] = base;
    s.x[16] = index;
    if (slots) {
        assert(slot_run(&s) == SLOT_EXIT);
        assert(s.pc == (uintptr_t)(code + 1));
    } else {
        assert(a64_step(&s, code[0]) == A64_NEXT);
    }
    assert(s.x[16] == (uint64_t)(int64_t)expected);
    assert(s.x[17] == base);
}

int main(void) {
    assert(a2x_dock_tables("/System/Library/CoreServices/Dock.app/Contents/MacOS/Dock"));
    assert(a2x_dock_tables("/System/Library/CoreServices/Dock.app/Contents/XPCServices/"
                           "DockHelper.xpc/Contents/MacOS/DockHelper"));
    assert(!a2x_dock_tables("/Applications/Dock.app/Contents/MacOS/Dock"));
    assert(!a2x_dock_tables("/tmp/DockHelper"));
    assert(!a2x_dock_tables("/System/Library/CoreServices/Dock.app/Contents/MacOS/Dock2"));
    int32_t word = -42;
    assert(!a64_table_view);
    load(0, (uintptr_t)&word, 0, word);
    table = (uintptr_t)mmap(NULL, getpagesize(), PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
    assert(table != (uintptr_t)MAP_FAILED);
    a64_table_view = view;
    slot_opt = OPT_INPLACE | OPT_RSP | OPT_NOZX;
    assert(slot_image_add((uintptr_t)code, sizeof code) == 0);
    for (int slots = 0; slots < 2; slots++) {
        for (int i = 0; i < 3; i++) load(slots, table, i, offsets[i]);
        /* A previously sealed page can be opened, and the mapping can change. */
        uintptr_t saved = table;
        assert(!mprotect((void *)saved, getpagesize(), PROT_READ | PROT_WRITE));
        table = 0;
        memcpy((void *)saved, &word, sizeof word);
        load(slots, saved, 0, word);
        table = saved;
        assert(!mprotect((void *)saved, getpagesize(), PROT_NONE));
        load(slots, table, 0, offsets[0]);
        _Alignas(4) char bytes[8];
        memcpy(bytes + 1, &word, sizeof word);
        unsigned before = reads;
        load(slots, (uintptr_t)bytes + 1, 0, word);
        assert(reads == before);
    }
    assert(!munmap((void *)table, getpagesize()));
    puts("Dock table paths, signed offsets, page changes and unaligned reads passed");
}
