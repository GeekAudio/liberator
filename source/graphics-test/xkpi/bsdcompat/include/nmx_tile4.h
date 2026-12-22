/*
 * Intel Tile4 addressing and the CPU copy from a linear surface into a Tile4 one. Pure C over plain types, shared by the
 * i915 scan-out code (override/i915/nmx_i915_tiled.c) and the host test (tools/test_tile4.py), which checks every byte of a
 * tile against Mesa's own routine.
 *
 * Tile4 (Xe-HP / Xe-LPD and later) is a 4 KiB tile, 128 bytes wide and 32 rows high. The tile is cut into 64-byte cells
 * that each hold 4 rows of a 16-byte column (row r of the cell starts 16*r bytes in). Cells go in 512-byte blocks of 8: the
 * 4x2 cells of one block are numbered across (4 columns of 16 bytes = 64 bytes of a row) and then down (2 cell rows = 8 rows),
 * the tile's left block is cell columns 0-3 and its right block 4-7, and the four 8-row bands follow one another. So for a
 * byte at (x, y) inside the tile:
 *     band = y / 8, cellrow = (y / 4) % 2, row = y % 4, column = x / 16
 *     offset = band * 1024 + (column / 4) * 512 + cellrow * 256 + (column % 4) * 64 + row * 16 + x % 16
 * A surface is a grid of tiles in row-major order; its pitch is the tile count per row times 128.
 * The layout is as documented in Mesa's isl_tiled_memcpy.c (MIT), which is the test's oracle; this is our own code.
 */
#ifndef NMX_TILE4_H_INCLUDED   /* not NMX_TILE4_H, which is the tile height below */
#define NMX_TILE4_H_INCLUDED

#include <stdint.h>
#include <string.h>

#define NMX_TILE4_W 128u
#define NMX_TILE4_H 32u
#define NMX_TILE4_BYTES 4096u

/* byte offset inside one tile of the byte at (x, y), x < 128, y < 32 */
static inline uint32_t nmx_tile4_in_tile(uint32_t x, uint32_t y)
{
    uint32_t column = x / 16;
    return (y / 8) * 1024 + (column / 4) * 512 + ((y / 4) % 2) * 256 + (column % 4) * 64 + (y % 4) * 16 + x % 16;
}

/* byte offset in a surface that is `tiles_per_row` tiles wide of the byte at (x_bytes, y) */
static inline uint64_t nmx_tile4_offset(uint32_t x_bytes, uint32_t y, uint32_t tiles_per_row)
{
    uint64_t tile = (uint64_t)(y / NMX_TILE4_H) * tiles_per_row + x_bytes / NMX_TILE4_W;
    return tile * NMX_TILE4_BYTES + nmx_tile4_in_tile(x_bytes % NMX_TILE4_W, y % NMX_TILE4_H);
}

static inline uint32_t nmx_tile4_tiles_per_row(uint32_t width_bytes) { return (width_bytes + NMX_TILE4_W - 1) / NMX_TILE4_W; }
static inline uint32_t nmx_tile4_rows_padded(uint32_t height) { return (height + NMX_TILE4_H - 1) / NMX_TILE4_H * NMX_TILE4_H; }
static inline uint64_t nmx_tile4_size(uint32_t width_bytes, uint32_t height)
{
    return (uint64_t)nmx_tile4_tiles_per_row(width_bytes) * (nmx_tile4_rows_padded(height) / NMX_TILE4_H) * NMX_TILE4_BYTES;
}

/*
 * Copy a linear surface (width_bytes per row, a multiple of 16, src_pitch apart) into a Tile4 surface. Rows are copied in
 * 16-byte pieces, each of which is contiguous in both layouts. The rows to copy are [y0, y1); rows outside the linear surface
 * are not touched.
 */
static inline void nmx_tile4_copy_in(uint8_t *dst, const uint8_t *src, uint32_t src_pitch, uint32_t width_bytes,
                                     uint32_t y0, uint32_t y1)
{
    uint32_t tpr = nmx_tile4_tiles_per_row(width_bytes), y, x;

    for (y = y0; y < y1; y++) {
        const uint8_t *row = src + (uint64_t)y * src_pitch;
        uint32_t ty = y / NMX_TILE4_H, iy = y % NMX_TILE4_H;
        uint32_t band = (iy / 8) * 1024 + ((iy / 4) % 2) * 256 + (iy % 4) * 16;

        for (x = 0; x < width_bytes; x += 16) {
            uint32_t tx = x / NMX_TILE4_W, column = (x % NMX_TILE4_W) / 16;
            uint8_t *d = dst + ((uint64_t)ty * tpr + tx) * NMX_TILE4_BYTES + band + (column / 4) * 512 + (column % 4) * 64;

            memcpy(d, row + x, 16);
        }
    }
}


/*
 * Damage: WindowServer writes the linear buffer directly and nothing tells the driver which rows changed, so the rows are
 * compared instead. The surface is cut into bands of one tile height (32 rows); a 64-bit hash of each band's linear bytes
 * is kept from the last copy, and only the bands whose hash differs are copied again. This reads every linear byte each time
 * (a read, which is cheaper than the scattered 16-byte writes it saves) but writes only what changed, and an unchanged
 * desktop writes nothing. `hash` has nmx_tile4_bands(height) entries and `known` the same number of flags, both zeroed by
 * the caller before the first call (the first call copies everything). Returns the number of bands copied.
 */
static inline uint32_t nmx_tile4_bands(uint32_t height) { return (height + NMX_TILE4_H - 1) / NMX_TILE4_H; }

static inline uint64_t nmx_band_hash(const uint8_t *src, uint32_t pitch, uint32_t width_bytes, uint32_t y0, uint32_t y1)
{
    uint64_t h = 0x9e3779b97f4a7c15ull ^ ((uint64_t)width_bytes << 20) ^ y0;
    uint32_t y, x;

    for (y = y0; y < y1; y++) {
        const uint8_t *row = src + (uint64_t)y * pitch;

        for (x = 0; x + 8 <= width_bytes; x += 8) {
            uint64_t w;

            memcpy(&w, row + x, 8);
            h = (h ^ w) * 0xff51afd7ed558ccdull;
            h ^= h >> 32;
        }
    }
    return h;
}

static inline uint32_t nmx_tile4_copy_changed(uint8_t *dst, const uint8_t *src, uint32_t src_pitch, uint32_t width_bytes,
                                              uint32_t height, uint64_t *hash, uint8_t *known)
{
    uint32_t b, nb = nmx_tile4_bands(height), copied = 0;

    for (b = 0; b < nb; b++) {
        uint32_t y0 = b * NMX_TILE4_H, y1 = y0 + NMX_TILE4_H > height ? height : y0 + NMX_TILE4_H;
        uint64_t h = nmx_band_hash(src, src_pitch, width_bytes, y0, y1);

        if (known[b] && hash[b] == h)
            continue;
        nmx_tile4_copy_in(dst, src, src_pitch, width_bytes, y0, y1);
        hash[b] = h;
        known[b] = 1;
        copied++;
    }
    return copied;
}

#endif
