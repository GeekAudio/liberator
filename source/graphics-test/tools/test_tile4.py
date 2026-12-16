#!/usr/bin/env python3
"""Tile4 addressing and the CPU copy into a Tile4 surface (nmx_tile4.h), checked byte for byte against Mesa's routine
(tools/oracle/mesa_linear_to_tile4.h, MIT, used here only as the oracle).
  usage: test_tile4.py"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
INC = ROOT / "xkpi/bsdcompat/include"
ORA = ROOT / "tools/oracle"
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


C = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mesa_linear_to_tile4.h"
#include "nmx_tile4.h"
static void *cp(void *d, const void *s, size_t n) { return memcpy(d, s, n); }
/* Mesa's routine copies the region [x1,x2)x[y1,y2) of one tile; call it for a whole tile */
static void oracle_tile(uint8_t *tile, const uint8_t *lin, uint32_t pitch) {
    linear_to_tile4(0, 0, 128, 128, 0, 32, (char *)tile, (const char *)lin, (int32_t)pitch, 0, cp, cp);
}
int main(void) {
    int bad_tile = 0, bad_off = 0, bad_surface = 0, bad_partial = 0;
    /* 1. every byte of a 128x32 tile: the oracle, our offset function, and our copy */
    uint8_t lin[128 * 32], a[4096], b[4096];
    for (int i = 0; i < 128 * 32; i++) lin[i] = (uint8_t)(i * 7 + (i >> 8) * 13 + 1);
    memset(a, 0, sizeof a); memset(b, 0, sizeof b);
    oracle_tile(a, lin, 128);
    nmx_tile4_copy_in(b, lin, 128, 128, 0, 32);
    if (memcmp(a, b, 4096)) bad_tile = 1;
    for (uint32_t y = 0; y < 32; y++) for (uint32_t x = 0; x < 128; x++)
        if (a[nmx_tile4_in_tile(x, y)] != lin[y * 128 + x]) bad_off++;
    /* 2. a surface of 3 x 2 tiles (384 bytes x 64 rows): each tile against the oracle on its own region */
    uint32_t W = 384, H = 64, P = 400;
    uint8_t *L = malloc((size_t)P * H), *T = calloc(1, nmx_tile4_size(W, H)), *R = calloc(1, nmx_tile4_size(W, H));
    for (uint32_t i = 0; i < P * H; i++) L[i] = (uint8_t)(i * 31 + (i >> 9) + 5);
    nmx_tile4_copy_in(T, L, P, W, 0, H);
    for (uint32_t ty = 0; ty < H / 32; ty++) for (uint32_t tx = 0; tx < W / 128; tx++)
        oracle_tile(R + ((size_t)ty * (W / 128) + tx) * 4096, L + (size_t)ty * 32 * P + tx * 128, P);
    if (memcmp(T, R, nmx_tile4_size(W, H))) bad_surface = 1;
    for (uint32_t y = 0; y < H; y += 5) for (uint32_t x = 0; x < W; x += 3)
        if (T[nmx_tile4_offset(x, y, W / 128)] != L[(size_t)y * P + x]) bad_off++;
    /* 3. a partial band of rows leaves the others alone */
    memset(T, 0xee, nmx_tile4_size(W, H));
    nmx_tile4_copy_in(T, L, P, W, 8, 16);
    for (uint32_t y = 0; y < H; y++) for (uint32_t x = 0; x < W; x += 16) {
        int inside = y >= 8 && y < 16;
        int same = T[nmx_tile4_offset(x, y, W / 128)] == L[(size_t)y * P + x];
        if (inside != same && !(inside == 0 && L[(size_t)y * P + x] == 0xee)) bad_partial++;
    }
    /* 4. damage: only the bands whose linear bytes changed are copied, and the result always equals a full copy */
    {
        uint32_t DW = 384, DH = 100, DP = 400, nb = nmx_tile4_bands(DH);
        uint8_t *lin2 = malloc((size_t)DP * DH), *t2 = calloc(1, nmx_tile4_size(DW, DH)), *full = calloc(1, nmx_tile4_size(DW, DH));
        uint64_t hash[8] = { 0 }; uint8_t known[8] = { 0 };
        for (uint32_t i = 0; i < DP * DH; i++) lin2[i] = (uint8_t)(i * 5 + 3);
        uint32_t first = nmx_tile4_copy_changed(t2, lin2, DP, DW, DH, hash, known);
        uint32_t again = nmx_tile4_copy_changed(t2, lin2, DP, DW, DH, hash, known);
        lin2[(size_t)40 * DP + 200] ^= 0x55;                                  /* row 40 is in band 1 */
        uint32_t one = nmx_tile4_copy_changed(t2, lin2, DP, DW, DH, hash, known);
        lin2[(size_t)99 * DP + 383] ^= 0x01; lin2[(size_t)3 * DP] ^= 0x80;    /* the last (short) band and band 0 */
        uint32_t two = nmx_tile4_copy_changed(t2, lin2, DP, DW, DH, hash, known);
        lin2[(size_t)50 * DP + 390] ^= 0xff;                                  /* the pitch padding beyond the width: not part of the picture */
        uint32_t pad = nmx_tile4_copy_changed(t2, lin2, DP, DW, DH, hash, known);
        nmx_tile4_copy_in(full, lin2, DP, DW, 0, DH);
        printf("bands=%u first=%u again=%u one=%u two=%u pad=%u equal=%d\n", nb, first, again, one, two, pad, memcmp(t2, full, nmx_tile4_size(DW, DH)) == 0);
    }
    printf("tile=%d off=%d surface=%d partial=%d\n", bad_tile, bad_off, bad_surface, bad_partial);
    printf("size=%llu rows=%u tpr=%u\n", (unsigned long long)nmx_tile4_size(1920 * 4, 1080), nmx_tile4_rows_padded(1080), nmx_tile4_tiles_per_row(1920 * 4));
    return 0; }
'''
with tempfile.TemporaryDirectory() as t:
    src = pathlib.Path(t) / "t.c"; src.write_text(C)
    exe = pathlib.Path(t) / "t"
    r = subprocess.run(["cc", "-std=gnu11", "-w", f"-I{INC}", f"-I{ORA}", str(src), "-o", str(exe)], capture_output=True, text=True)
    check("the test and Mesa's oracle compile", r.returncode == 0, r.stderr[:300])
    out = subprocess.run([str(exe)], capture_output=True, text=True).stdout if r.returncode == 0 else ""
check("one whole tile: our copy equals Mesa's byte for byte", "tile=0" in out)
check("our offset function names the byte Mesa put there, for every byte of a tile", "off=0" in out)
check("a surface of 3 x 2 tiles with a padded source pitch equals Mesa's tile by tile", "surface=0" in out)
check("copying a band of rows leaves the other rows untouched", "partial=0" in out)
check("damage: the first copy writes every band, an unchanged buffer none", "bands=4 first=4 again=0" in out)
check("damage: one changed pixel writes one band; changes in the first and the short last band write two; padding beyond the width writes none",
      "one=1 two=2 pad=0" in out)
check("damage: after any sequence of changes the tiled surface equals a full copy", "equal=1" in out)
check("a 1920x1080 surface is 60 x 34 tiles (1088 rows)", "size=8355840 rows=1088 tpr=60" in out, out.strip().splitlines()[-1] if out else "")
