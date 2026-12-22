# Tile4 scan-out: what it costs, and the measurement that decides whether it stays

`nmxfb_tile=1` (Intel, shared buffer) scans out a Tile4 buffer. WindowServer still draws into a linear buffer, so each
vertical blank the framebuffer copies the 32-row bands whose bytes changed into the tiled buffer
(`xkpi/bsdcompat/include/nmx_tile4.h`, `tileTick` in `xkpi/xnu/nmx_fb.cpp`). Off by default.

## Cost, from the code

- Every look at the linear buffer reads all of it: about 8 MB per frame at 1920x1080 and 32 MB at 3840x2160 (4 bytes a pixel),
  so 0.5 and 2 GB/s of reads at 60 Hz. After four blanks with no change the desktop counts as idle and the buffer is looked
  at every fourth blank (125 MB/s at 1080p, 500 MB/s at 4K).
- Writes happen only for bands that changed: nothing for an idle desktop, a few bands for a cursor or a clock, the whole surface
  for full-screen video or a game.
- The saving is on the display engine's side: tiled memory is read with fewer, larger bursts than a linear scan-out.
  Whether that is worth the CPU reads and writes is not known without measuring. The KEEP rule is "measurably better or removed".

## What the tester measures

Two boots of the same Mac, the same display mode, the same content, nothing else running:
A. without `nmxfb_tile` (linear scan-out), B. with `nmxfb_tile=1`. Three runs of each, alternating A B A B A B.
Content, one run each: (1) an idle desktop with a clock, 120 s; (2) a 60 fps full-screen video loop, 120 s; (3) dragging a window
continuously, 120 s.

Per run, in a root shell:

    sudo powermetrics --samplers cpu_power -i 1000 -n 120 > run-<A|B>-<content>-<n>.txt   # package (and, if shown, DRAM) power
    top -l 120 -s 1 -stats pid,command,cpu | grep -E 'kernel_task|WindowServer' > cpu-<A|B>-<content>-<n>.txt
    ioreg -r -c NMXGPUFB -d 1 | grep -E 'nullmoth-tile'                                        # B only: copy time, syncs, bands

`nullmoth-tile-copy-ns` and `nullmoth-tile-syncs` are cumulative; their difference over the run divided by 120 s is the CPU
time the copy takes per second; `nullmoth-tile-bands` over syncs is the average damage (a band is 32 rows).
`tools/tile4_measure.py <dir>` reads the files above and prints, per content, the mean package power, kernel_task CPU and
the copy figures for A and B, with the spread over the three runs.

## Decision

Keep Tile4 scan-out only if, for at least one content, B shows lower package power than A by more than twice the largest
spread among the A runs, and no content shows B worse by that margin. Otherwise remove `nmxfb_tile`, `nmx_i915_tiled.c` and
the tile code in the bridge (the Tile4 layout test stays as a record).

## Compression (CCS) is not built, and why

Render compression means the display engine reads a compressed copy of the picture plus an auxiliary surface that says how each
block is compressed. The pieces missing here, all on the producer side:

1. The auxiliary surface: a second GEM allocation (or, on parts with flat CCS, a reserved range of local memory) laid out for the
   framebuffer's size, mapped through the GGTT, with its own pitch and offset in the framebuffer description.
2. A clear-colour value surface for the modifiers that use one.
3. A producer that writes compressed data: only the GPU's render or blitter engine can produce it (the compression is a hardware
   format, not a byte layout the CPU can write). WindowServer's writes into the linear buffer, and this driver's CPU copy, can
   only produce uncompressed pixels, and an uncompressed buffer behind a compressed modifier displays garbage.
4. A way to run the GPU's blitter with compression enabled from the bridge (a request on the blitter engine with the aux surface
   bound). i915 has no such helper for a scan-out buffer; it would be new batch-building code per generation (the copy
   command's compression bits differ on Xe-HP, DG2 and Meteor Lake).

Without 3 and 4 there is nothing correct to display, so nothing was written beyond the modifier selection
(`nmx_scanout_modifier.h`), which only chooses among modifiers a plane lists.
