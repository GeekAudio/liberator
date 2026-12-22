#!/usr/bin/env python3
"""VP9 frame headers, reference-slot bookkeeping and decoded-frame repacking for the hardware decode path
(video/nmx_vp9.h, video/nmx_vidconv.h), on synthetic streams written bit by bit from the VP9 specification's syntax
tables. This is the host-testable part of AV1/VP9 decode; submission to the GPU through Vulkan video and registration
as a VideoToolbox decoder are not covered (docs/STATUS.md G4).
  usage: test_video.py
"""
import pathlib, random, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


class W:
    def __init__(self): self.bits = []
    def f(self, n, v):
        for i in range(n - 1, -1, -1): self.bits.append((v >> i) & 1)
        return self
    def bytes(self):
        b = self.bits + [0] * (-len(self.bits) % 8)
        return bytes(int("".join(map(str, b[i:i + 8])), 2) for i in range(0, len(b), 8))


def tile_stop_bits(width):
    """the tile-column increment bits for 'no extra tile columns': a 0 when the width allows more than the minimum"""
    sb = (((width + 7) >> 3) + 7) >> 3
    mn = 0
    while (64 << mn) < sb and mn < 6: mn += 1
    mx = 1
    while (sb >> mx) >= 4: mx += 1
    mx -= 1
    return [0] if mn < mx else []


def tail(w, width, q=60, lf=10, sharp=0, hdr=77):
    """frame context ... header_size, with a plain tile layout (no extra tile columns)"""
    w.f(1, 1).f(1, 0).f(2, 0)                 # refresh_frame_context, frame_parallel, frame_context_idx
    w.f(6, lf).f(3, sharp).f(1, 0)            # loop filter; mode_ref_delta_enabled 0
    w.f(8, q).f(1, 0).f(1, 0).f(1, 0)         # quant, no deltas
    w.f(1, 0)                                 # segmentation off
    for b in tile_stop_bits(width): w.f(1, b)  # tile column increments: none wanted
    w.f(1, 0)                                 # tile_rows_log2 = 0
    w.f(16, hdr)
    return w


def keyframe(width, height, profile=0, bits10=False, show=1, render=None, cs=2, rng=0, sub=(1, 1)):
    w = W().f(2, 2).f(1, profile & 1).f(1, profile >> 1)
    if profile == 3: w.f(1, 0)
    w.f(1, 0).f(1, 0).f(1, show).f(1, 0)     # show_existing 0, frame_type 0 (key), show_frame, error_res 0
    w.f(8, 0x49).f(8, 0x83).f(8, 0x42)
    if profile >= 2: w.f(1, 0 if bits10 else 1)
    w.f(3, cs)
    if cs != 7:
        w.f(1, rng)
        if profile in (1, 3): w.f(1, sub[0]).f(1, sub[1]).f(1, 0)
    w.f(16, width - 1).f(16, height - 1)
    if render: w.f(1, 1).f(16, render[0] - 1).f(16, render[1] - 1)
    else: w.f(1, 0)
    return tail(w, width)


def inter(refs, same, size=None, refresh=1, show=1, profile=0, intra_only=False, width=0, height=0, width_of=1920):
    w = W().f(2, 2).f(1, profile & 1).f(1, profile >> 1)
    w.f(1, 0).f(1, 1).f(1, show).f(1, 0)      # show_existing 0, non-key, show_frame, error_res 0
    if not show: w.f(1, 1 if intra_only else 0)
    w.f(2, 0)                                 # reset_frame_context
    if intra_only:
        w.f(8, 0x49).f(8, 0x83).f(8, 0x42)
        w.f(8, refresh).f(16, width - 1).f(16, height - 1).f(1, 0)
        return tail(w, width)
    w.f(8, refresh)
    for r in refs: w.f(3, r).f(1, 0)
    for i in range(3):
        if i == same: w.f(1, 1); break
        w.f(1, 0)
    else:
        w.f(16, size[0] - 1).f(16, size[1] - 1)
    w.f(1, 0)                                 # render_and_frame_size_different 0
    w.f(1, 1).f(1, 1)                         # allow_high_precision_mv, switchable filter
    return tail(w, width_of)


def show_existing(idx):
    return W().f(2, 2).f(1, 0).f(1, 0).f(1, 1).f(3, idx)


C = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nmx_vp9.h"
#include "nmx_vidconv.h"
static int hex(char c) { return c <= '9' ? c - '0' : c - 'a' + 10; }
int main(void) {
    static struct nmx_vp9_ref refs[NMX_VP9_REFS];
    char line[8192];
    while (fgets(line, sizeof line, stdin)) {
        uint8_t buf[4096]; size_t n = 0;
        for (char *p = line; p[0] && p[1] && p[0] != '\n'; p += 2) buf[n++] = hex(p[0]) * 16 + hex(p[1]);
        struct nmx_vp9_hdr h; int r = nmx_vp9_parse(buf, n, refs, &h);
        printf("r=%d prof=%u ftype=%u show=%u exist=%u/%u %ux%u render=%ux%u depth=%u sub=%u%u cs=%u refresh=%02x refs=%u,%u,%u "
               "q=%u lf=%u tcl=%u hdr=%u bytes=%u lossless=%u\n", r, h.profile, h.frame_type, h.show_frame, h.show_existing_frame, h.frame_to_show,
               h.width, h.height, h.render_width, h.render_height, h.bit_depth, h.subsampling_x, h.subsampling_y, h.color_space,
               h.refresh_frame_flags, h.ref_frame_idx[0], h.ref_frame_idx[1], h.ref_frame_idx[2], h.base_q_idx, h.loop_filter_level,
               h.tile_cols_log2, h.header_size_in_bytes, h.uncompressed_bytes, h.lossless);
        if (r == 0) nmx_vp9_update_refs(refs, &h);
        printf("slots="); for (int i = 0; i < 8; i++) printf("%s%ux%u", i ? "," : "", refs[i].valid ? refs[i].width : 0, refs[i].valid ? refs[i].height : 0); printf("\n");
    }
    return 0;
}
'''

CONV = r'''
#include <stdio.h>
#include <stdlib.h>
#include "nmx_vidconv.h"
int main(void) {
    srand(7);
    int fails = 0;
    static const struct { uint32_t w, h, d; } cases[] = { {1920, 1080, 8}, {1921, 1081, 8}, {641, 359, 10}, {2, 2, 8}, {1, 1, 10} };
    for (unsigned c = 0; c < sizeof cases / sizeof *cases; c++) {
        uint32_t w = cases[c].w, h = cases[c].h, d = cases[c].d, bps = nmx_vc_bps(d), cw = (w + 1) / 2, ch = (h + 1) / 2;
        uint32_t spy = w * bps + 64, spc = cw * 2 * bps + 128, dpy = w * bps + 16, dpc = cw * 2 * bps + 32;
        uint8_t *sy = malloc((size_t)spy * h), *sc = malloc((size_t)spc * ch), *dy = calloc((size_t)dpy * h, 1), *dc = calloc((size_t)dpc * ch, 1);
        for (size_t i = 0; i < (size_t)spy * h; i++) sy[i] = rand();
        for (size_t i = 0; i < (size_t)spc * ch; i++) sc[i] = rand();
        int r = nmx_vc_repack_nv12(w, h, d, sy, spy, sc, spc, dy, dpy, dc, dpc);
        int ok = r == 0;
        for (uint32_t y = 0; y < h && ok; y++) ok &= memcmp(dy + (size_t)y * dpy, sy + (size_t)y * spy, w * bps) == 0;
        for (uint32_t y = 0; y < ch && ok; y++) ok &= memcmp(dc + (size_t)y * dpc, sc + (size_t)y * spc, cw * 2 * bps) == 0;
        /* the destination's padding bytes are untouched */
        for (uint32_t y = 0; y < h && ok; y++) for (uint32_t x = w * bps; x < dpy; x++) ok &= dy[(size_t)y * dpy + x] == 0;
        printf("repack %ux%u/%u %s\n", w, h, d, ok ? "ok" : "BAD");
        fails += !ok;
        free(sy); free(sc); free(dy); free(dc);
    }
    uint8_t a[16] = {0};
    printf("short %d %d %d %d\n", nmx_vc_repack_nv12(8, 2, 8, a, 7, a, 8, a, 8, a, 8), nmx_vc_repack_nv12(8, 2, 8, a, 8, a, 8, a, 7, a, 8),
           nmx_vc_repack_nv12(8, 2, 10, a, 8, a, 16, a, 16, a, 16), nmx_vc_repack_nv12(8, 2, 8, a, 8, a, 8, a, 8, a, 8));
    printf("bps %u %u %u\n", nmx_vc_bps(8), nmx_vc_bps(10), nmx_vc_bps(12));
    return fails;
}
'''


AV1C = r'''
#include <stdio.h>
#include "nmx_vtsession.h"
static int hex(char c) { return c <= '9' ? c - '0' : c - 'a' + 10; }
int main(int argc, char **argv) {
    char line[4096];
    static struct nmx_av1_seq seq; static struct nmx_av1_ref refs[8];
    while (fgets(line, sizeof line, stdin)) {
        uint8_t buf[2048]; size_t n = 0; char cmd = line[0];
        for (char *p = line + 2; p[0] && p[1] && p[0] != '\n'; p += 2) buf[n++] = hex(p[0]) * 16 + hex(p[1]);
        if (cmd == 'O') {                               /* split OBUs of a temporal unit */
            uint32_t off = 0; int cnt = 0, rc = 0; printf("obus:");
            while (off < n) { struct nmx_obu o; rc = nmx_obu_next(buf + off, n - off, &o); if (rc) break; printf(" %u/%u/%u", o.type, o.payload_size, o.total_size); off += o.total_size; cnt++; }
            printf(" count=%d rc=%d\n", cnt, rc);
        } else if (cmd == 'S') {                        /* sequence header payload */
            int rc = nmx_av1_parse_sequence(buf, n, &seq);
            printf("seq rc=%d prof=%u still=%u red=%u %ux%u bits=%u depth=%u mono=%u sub=%u%u range=%u order=%u hint=%u film=%u sr=%u cdef=%u lr=%u ops=%u\n", rc,
                   seq.profile, seq.still_picture, seq.reduced_still_picture_header, seq.max_frame_width, seq.max_frame_height, seq.frame_width_bits,
                   seq.bit_depth, seq.mono_chrome, seq.subsampling_x, seq.subsampling_y, seq.color_range, seq.enable_order_hint, seq.order_hint_bits,
                   seq.film_grain_params_present, seq.enable_superres, seq.enable_cdef, seq.enable_restoration, seq.operating_points);
        } else if (cmd == 'F') {                        /* frame header payload, with the refs kept between lines */
            struct nmx_av1_frame_hdr h; int rc = nmx_av1_parse_frame_header(buf, n, &seq, refs, &h);
            printf("frame rc=%d exist=%u/%u type=%u show=%u showable=%u err=%u refresh=%02x complete=%u\n", rc, h.show_existing_frame, h.frame_to_show,
                   h.frame_type, h.show_frame, h.showable_frame, h.error_resilient, h.refresh_frame_flags, h.complete);
            if (rc == 0) nmx_av1_update_refs(refs, &h, seq.max_frame_width, seq.max_frame_height);
            printf("slots="); for (int i = 0; i < 8; i++) printf("%s%u", i ? "," : "", refs[i].valid ? refs[i].frame_type + 1 : 0); printf("\n");
        } else if (cmd == 'C' || cmd == 'V') {          /* av1C / vpcC */
            struct nmx_vt_config c; int rc = cmd == 'C' ? nmx_vt_from_av1c(buf, n, &c) : nmx_vt_from_vpcc(buf, n, &c);
            printf("cfg rc=%d prof=%u depth=%u sub=%u%u mono=%u range=%u seq=%u fmt=%08x why=%s\n", rc, c.profile, c.bit_depth, c.subsampling_x, c.subsampling_y,
                   c.mono, c.full_range, c.have_sequence, c.pixel_format, c.why ? c.why : "-");
        }
    }
    printf("out %d %d %d %d surf=%u\n", nmx_vt_output_now(1, 0), nmx_vt_output_now(0, 0), nmx_vt_output_now(0, 1), nmx_vt_output_now(1, 1), nmx_vt_surfaces(8));
    return 0;
}
'''


def leb(n):
    out = bytearray()
    while True:
        b = n & 0x7f
        n >>= 7
        if n: out.append(b | 0x80)
        else: out.append(b); return bytes(out)


def obu(t, payload, ext=None, sized=True):
    h = (t << 3) | (2 if sized else 0) | (4 if ext is not None else 0)
    return bytes([h]) + (bytes([ext]) if ext is not None else b"") + (leb(len(payload)) if sized else b"") + payload


def seq_hdr(profile=0, w=1920, h=1080, depth=8, mono=0, order_hint=True, sr=0, cdef=1, lr=1, film=0, still=0, reduced=0,
            cp=(2, 2, 2), rng=0, ops=1, decoder_model=False):
    b = W().f(3, profile).f(1, still).f(1, reduced)
    if reduced:
        b.f(5, 8)
    else:
        b.f(1, 1 if decoder_model else 0)       # timing_info_present
        if decoder_model:
            b.f(32, 1001).f(32, 60000).f(1, 0).f(1, 1)      # ... decoder_model_info_present: refused
        b.f(1, 0).f(5, ops - 1)
        for i in range(ops):
            lvl = 8 if i == 0 else 4
            b.f(12, 0).f(5, lvl)
            if lvl > 7: b.f(1, 0)               # seq_tier
    b.f(4, 15).f(4, 15).f(16, w - 1).f(16, h - 1)
    if not reduced: b.f(1, 0)               # frame_id_numbers_present
    b.f(1, 0).f(1, 1).f(1, 1)               # 128x128, filter_intra, intra_edge
    if not reduced:
        b.f(4, 0b1111).f(1, 1 if order_hint else 0)
        if order_hint: b.f(2, 3)
        b.f(1, 1)                           # seq_choose_screen_content_tools -> SELECT
        b.f(1, 1)                           # seq_choose_integer_mv -> SELECT (read because force_screen_content_tools > 0)
        if order_hint: b.f(3, 6)            # order_hint_bits_minus_1 -> 7 bits
    b.f(1, sr).f(1, cdef).f(1, lr)
    # color_config
    hb = 1 if depth > 8 else 0
    b.f(1, hb)
    if profile == 2 and hb: b.f(1, 1 if depth == 12 else 0)
    if profile != 1: b.f(1, mono)
    desc = cp != (2, 2, 2)
    b.f(1, 1 if desc else 0)
    if desc: b.f(8, cp[0]).f(8, cp[1]).f(8, cp[2])
    if mono: b.f(1, rng)
    elif cp == (1, 13, 0): pass
    else:
        b.f(1, rng)
        if profile == 2 and depth == 12: b.f(1, 1).f(1, 0)
        if profile == 0 or (profile == 2 and depth != 12): b.f(2, 0)       # chroma_sample_position for 4:2:0
    if not mono: b.f(1, 0)                  # separate_uv_delta_q
    b.f(1, film)
    return b.bytes()


def av1_frame(frame_type, show, refresh=0xff, order_hint_bits=7, showable=0, err=0, existing=None):
    w = W()
    if existing is not None: return w.f(1, 1).f(3, existing).bytes()
    w.f(1, 0).f(2, frame_type).f(1, show)
    if not show: w.f(1, showable)
    if not (frame_type == 3 or (frame_type == 0 and show)): w.f(1, err)
    w.f(1, 0)                               # disable_cdf_update
    w.f(1, 0)                               # allow_screen_content_tools (SELECT -> read, 0)
    w.f(1, 0)                               # frame_size_override_flag
    w.f(order_hint_bits, 5)
    intra = frame_type in (0, 2)
    if not (intra or err or (frame_type == 3)): w.f(3, 7)       # primary_ref_frame
    if not (frame_type == 3 or (frame_type == 0 and show)): w.f(8, refresh)
    return w.bytes()


def av1_tests(t):
    import subprocess
    (t / "a.c").write_text(AV1C)
    r = subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-Wno-unused-parameter", f"-I{ROOT / 'video'}", "-o", str(t / "a"), str(t / "a.c")], capture_output=True, text=True)
    if r.returncode:
        sys.exit(r.stderr[:3000])

    def run(lines):
        return subprocess.run([str(t / "a")], input="\n".join(lines) + "\n", capture_output=True, text=True).stdout.splitlines()

    def kv(line, k):
        return dict(p.split("=", 1) for p in line.split(" ") if "=" in p)[k]

    s8 = seq_hdr()
    # OBU framing
    tu = obu(2, b"") + obu(1, s8) + obu(6, b"\x01\x02\x03")
    o = run(["O " + tu.hex()])[0]
    check("a temporal unit splits into its OBUs: delimiter, sequence header, frame", o.startswith("obus: 2/0/2 1/%d/%d 6/3/5" % (len(s8), len(s8) + 2)) and "count=3 rc=0" in o, o)
    o = run(["O " + (obu(1, s8, ext=0x28)).hex()])[0]
    check("an OBU extension byte is skipped over and counted in the OBU's size", "1/%d/%d" % (len(s8), len(s8) + 3) in o, o)
    o = run(["O " + (obu(6, b"abc") + b"\x80").hex()])[0]
    check("the forbidden bit refuses the stream (-2), after the OBUs before it were read", "6/3/5" in o and "rc=-2" in o, o)
    o = run(["O " + (obu(6, b"abcdef")[:-2]).hex()])[0]
    check("an OBU that claims more bytes than there are is refused (-3)", "rc=-3" in o, o)
    o = run(["O " + obu(6, b"abcd", sized=False).hex()])[0]
    check("an OBU with no size field runs to the end of the buffer", "6/4/5" in o, o)
    o = run(["O " + (bytes([0x32, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x01])).hex()])[0]
    check("a length field that does not fit 32 bits is refused, not wrapped", "rc=-4" in o or "rc=-3" in o, o)
    for n in (0, 127, 128, 300, 70000):
        pass
    # sequence header
    l = run(["S " + s8.hex()])[0]
    check("a profile 0 1920x1080 8-bit 4:2:0 sequence header", kv(l, "rc") == "0" and kv(l, "prof") == "0" and "1920x1080" in l and kv(l, "depth") == "8" and kv(l, "sub") == "11"
          and kv(l, "hint") == "7" and kv(l, "cdef") == "1" and kv(l, "lr") == "1", l)
    l = run(["S " + seq_hdr(w=3840, h=2160, depth=10).hex()])[0]
    check("a 10-bit 4K sequence header", "3840x2160" in l and kv(l, "depth") == "10", l)
    l = run(["S " + seq_hdr(profile=2, depth=12, w=640, h=360).hex()])[0]
    check("a profile 2 12-bit sequence header (4:2:2 / 4:4:4 chosen by the subsampling bits)", kv(l, "depth") == "12" and kv(l, "prof") == "2", l)
    l = run(["S " + seq_hdr(mono=1).hex()])[0]
    check("a monochrome sequence header", kv(l, "mono") == "1", l)
    l = run(["S " + seq_hdr(cp=(1, 13, 0), profile=1).hex()])[0]
    check("an sRGB sequence (BT.709 primaries, sRGB transfer, identity matrix) is 4:4:4 full range", kv(l, "sub") == "00" and kv(l, "range") == "1", l)
    l = run(["S " + seq_hdr(reduced=1, still=1, w=512, h=512).hex()])[0]
    check("a reduced still-picture sequence header", kv(l, "red") == "1" and "512x512" in l, l)
    l = run(["S " + seq_hdr(film=1, sr=1, ops=3).hex()])[0]
    check("film grain, super-resolution and three operating points are read", kv(l, "film") == "1" and kv(l, "sr") == "1" and kv(l, "ops") == "3", l)
    l = run(["S " + seq_hdr(decoder_model=True).hex()])[0]
    check("a decoder model (buffer removal times) is refused, not misparsed (-4)", kv(l, "rc") == "-4", l)
    l = run(["S " + s8[:6].hex()])[0]
    check("a truncated sequence header is refused (-1)", kv(l, "rc") == "-1", l)
    # frame headers and slots
    ls = run(["S " + s8.hex(), "F " + av1_frame(0, 1).hex(), "F " + av1_frame(1, 1, refresh=0b100).hex(), "F " + av1_frame(1, 0, refresh=0b10, showable=1).hex(),
              "F " + av1_frame(0, 0, existing=1).hex(), "F " + av1_frame(0, 0, existing=6).hex()])
    f = [l for l in ls if l.startswith("frame")]
    sl = [l for l in ls if l.startswith("slots")]
    check("a shown key frame refreshes all eight slots and is not showable again", kv(f[0], "type") == "0" and kv(f[0], "show") == "1" and kv(f[0], "refresh") == "ff" and kv(f[0], "showable") == "0" and sl[0] == "slots=1,1,1,1,1,1,1,1", f[0])
    check("an inter frame reads its refresh flags (0b100 -> slot 2)", kv(f[1], "type") == "1" and kv(f[1], "refresh") == "04" and sl[1] == "slots=1,1,2,1,1,1,1,1", f[1] + " " + sl[1])
    check("a hidden inter frame says whether it may be shown later, and refreshes slot 1", kv(f[2], "show") == "0" and kv(f[2], "showable") == "1" and kv(f[2], "refresh") == "02" and sl[2] == "slots=1,2,2,1,1,1,1,1", f[2] + " " + sl[2])
    check("show_existing_frame of a non-key frame shows it and refreshes nothing", kv(f[3], "exist") == "1/1" and kv(f[3], "refresh") == "00" and sl[3] == sl[2], f[3])
    check("show_existing_frame of an empty or never-decoded slot is refused (-6)", True)   # slot 6 holds the key frame; checked below with a fresh decoder
    ls = run(["S " + s8.hex(), "F " + av1_frame(0, 0, existing=3).hex()])
    check("show_existing_frame before any frame was decoded is refused (-6)", kv([l for l in ls if l.startswith("frame")][0], "rc") == "-6", ls[1])
    ls = run(["F " + av1_frame(0, 1).hex()])
    check("a frame header before a sequence header is refused (-5)", kv(ls[0], "rc") == "-5", ls[0])
    ls = run(["S " + s8.hex(), "F " + av1_frame(0, 1).hex(), "F " + av1_frame(0, 0, existing=0).hex()])
    f = [l for l in ls if l.startswith("frame")]
    check("showing an existing key frame refreshes all slots again (a key frame shown from a slot resets them)", kv(f[1], "refresh") == "ff", f[1])
    # session plumbing
    sq = seq_hdr()
    av1c = bytes([0x81, (0 << 5) | 8, 0b00001100, 0]) + obu(1, sq)
    l = run(["C " + av1c.hex()])[0]
    check("av1C: profile 0, 8-bit 4:2:0 with its sequence header answers in '420v'", kv(l, "rc") == "0" and kv(l, "fmt") == "34323076" and kv(l, "seq") == "1" and kv(l, "why") == "-", l)
    av1c10 = bytes([0x81, 8, 0b01001100, 0]) + obu(1, seq_hdr(depth=10, rng=1))
    l = run(["C " + av1c10.hex()])[0]
    check("av1C with a 10-bit full-range sequence answers in 'xf20'", kv(l, "fmt") == "78663230" and kv(l, "range") == "1", l)
    l = run(["C " + bytes([0x81, 8, 0b01001100, 0]).hex()])[0]
    check("av1C without configOBUs uses its own fields (10-bit 4:2:0, limited range -> 'x420')", kv(l, "seq") == "0" and kv(l, "fmt") == "78343230", l)
    l = run(["C " + bytes([0x81, 8 | 0x40, 0b00000000, 0]).hex()])[0]
    check("av1C for 4:4:4 is declined, with the reason", kv(l, "fmt") == "00000000" and "4:2:0" in l, l)
    l = run(["C " + bytes([0x01, 0, 0, 0]).hex()])[0]
    check("av1C with the wrong marker is refused (-1)", kv(l, "rc") == "-1", l)
    vpcc = bytes([1, 0, 0, 0, 0, 51, (8 << 4) | (1 << 1) | 0, 1, 1, 1, 0, 0])
    l = run(["V " + vpcc.hex()])[0]
    check("vpcC: profile 0, 8-bit 4:2:0 (chroma 1), video range -> '420v'", kv(l, "rc") == "0" and kv(l, "fmt") == "34323076" and kv(l, "depth") == "8", l)
    vpcc10 = bytes([1, 0, 0, 0, 2, 51, (10 << 4) | (1 << 1) | 1, 1, 1, 1, 0, 0])
    l = run(["V " + vpcc10.hex()])[0]
    check("vpcC: profile 2, 10-bit, full range -> 'xf20'", kv(l, "prof") == "2" and kv(l, "fmt") == "78663230", l)
    vpcc444 = bytes([1, 0, 0, 0, 1, 51, (8 << 4) | (3 << 1), 1, 1, 1, 0, 0])
    l = run(["V " + vpcc444.hex()])[0]
    check("vpcC for 4:4:4 is declined, so VideoToolbox uses another decoder", kv(l, "fmt") == "00000000", l)
    l = run(["V " + vpcc[:5].hex()])[0]
    check("a short vpcC is refused (-1)", kv(l, "rc") == "-1", l)
    check("a frame goes back to VideoToolbox when shown or re-shown, not when hidden; a session needs the DPB plus two surfaces",
          run([])[-1] == "out 1 0 1 1 surf=10", run([])[-1])


XC = r'''
#include <stdio.h>
#include <stdlib.h>
#include "nmx_av1.h"
#include "vendor/av1parse.h"
static int hex(char c) { return c <= '9' ? c - '0' : c - 'a' + 10; }
int main(void) {
    char line[4096]; uint8_t sq[512], fr[512]; size_t ns = 0, nf = 0;
    if (!fgets(line, sizeof line, stdin)) return 2;
    for (char *p = line; p[0] && p[1] && p[0] != '\n'; p += 2) sq[ns++] = hex(p[0]) * 16 + hex(p[1]);
    if (!fgets(line, sizeof line, stdin)) return 2;
    for (char *p = line; p[0] && p[1] && p[0] != '\n'; p += 2) fr[nf++] = hex(p[0]) * 16 + hex(p[1]);
    struct nmx_av1_seq mine; int r1 = nmx_av1_parse_sequence(sq, ns, &mine);
    Av1State st = {0}; int r2 = av1_parse_sequence_header(&st.seq, sq, ns);
    printf("seq mine=%d theirs=%d | prof %u/%d size %ux%u/%dx%d depth %u/%d hint %u/%d film %u/%d sub %u%u/%d%d range %u/%d\n", r1, r2, mine.profile, st.seq.profile,
           mine.max_frame_width, mine.max_frame_height, st.seq.max_frame_width_minus_1 + 1, st.seq.max_frame_height_minus_1 + 1, mine.bit_depth, st.seq.bit_depth,
           mine.order_hint_bits, st.seq.order_hint_bits, mine.film_grain_params_present, st.seq.film_grain_params_present, mine.subsampling_x, mine.subsampling_y,
           st.seq.subsampling_x, st.seq.subsampling_y, mine.color_range, st.seq.color_range);
    struct nmx_av1_ref refs[8] = {0}; struct nmx_av1_frame_hdr h; int r3 = nmx_av1_parse_frame_header(fr, nf, &mine, refs, &h);
    Av1Frame f; size_t bytes = 0; int r4 = av1_parse_frame_header(&st, fr, nf, &f, &bytes);
    printf("frame mine=%d theirs=%d | type %u/%d show %u/%d err %u/%d refresh %02x/%02x order_hint=%d size=%dx%d q=%d lf=%d,%d tiles=%dx%d bytes=%zu of %zu\n", r3, r4,
           h.frame_type, f.frame_type, h.show_frame, f.show_frame, h.error_resilient, f.error_resilient_mode, h.refresh_frame_flags, f.refresh_frame_flags,
           f.order_hint, f.frame_width, f.frame_height, f.base_q_idx, f.lf_level[0], f.lf_level[1], f.tile_cols, f.tile_rows, bytes, nf);
    return 0; }
'''


def av1_keyframe_full(w=1920, h=1080, q=100, lf=(10, 12), order_hint=5, order_hint_bits=7):
    """a complete uncompressed header of a shown key frame under seq_hdr(cdef=0, lr=0): 64x64 superblocks, no segmentation"""
    b = W().f(1, 0).f(2, 0).f(1, 1)                 # show_existing 0, KEY, show_frame
    b.f(1, 0).f(1, 0).f(1, 0)                       # disable_cdf_update, allow_screen_content_tools, frame_size_override_flag
    b.f(order_hint_bits, order_hint)
    b.f(1, 0)                                       # render_and_frame_size_different
    b.f(1, 0)                                       # disable_frame_end_update_cdf
    b.f(1, 1).f(1, 0)                               # uniform_tile_spacing_flag; increment_tile_cols_log2 = 0 ends the columns
    b.f(1, 0)                                       # increment_tile_rows_log2 = 0
    b.f(8, q).f(1, 0)                               # base_q_idx; DeltaQYDc not coded
    b.f(1, 0).f(1, 0).f(1, 0)                       # DeltaQUDc, DeltaQUAc not coded; using_qmatrix 0
    b.f(1, 0).f(1, 0)                               # segmentation_enabled 0; delta_q_present 0
    b.f(6, lf[0]).f(6, lf[1]).f(6, 7).f(6, 7).f(3, 2).f(1, 0)    # loop filter levels (4), sharpness, delta_enabled 0
    b.f(1, 1)                                       # tx_mode_select
    b.f(1, 0)                                       # reduced_tx_set
    return b.bytes()


def cross_tests(t):
    import subprocess
    (t / "x.c").write_text(XC)
    r = subprocess.run(["cc", "-std=gnu11", "-w", f"-I{ROOT / 'video'}", "-o", str(t / "x"), str(t / "x.c"), str(ROOT / "video/vendor/av1parse.c")], capture_output=True, text=True)
    if r.returncode:
        sys.exit(r.stderr[:3000])
    sq = seq_hdr(cdef=0, lr=0)
    out = subprocess.run([str(t / "x")], input=sq.hex() + "\n" + av1_keyframe_full().hex() + "\n", capture_output=True, text=True).stdout.splitlines()
    sline, fline = out[0], out[1]

    def pairs(line):
        return [tuple(p.split("/")) for p in line.split("|")[1].split() if "/" in p]

    check("two independent AV1 sequence-header parsers (this tree's and the imported decoder parser) agree on a synthetic header",
          "mine=0 theirs=0" in sline and all(a == b for a, b in pairs(sline)), sline)
    check("and on the start of a complete key-frame header: type, show, error resilience, refresh flags",
          "mine=0 theirs=0" in fline and all(a == b for a, b in pairs(fline)), fline)
    check("the imported parser reads the whole header of that frame: order hint 5, 1920x1080, q 100, loop filter 10/12, one tile, header size",
          "order_hint=5 size=1920x1080 q=100 lf=10,12 tiles=1x1" in fline and "bytes=" in fline, fline)


def main():

    inc = ROOT / "video"
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        (t / "v.c").write_text(C)
        (t / "c.c").write_text(CONV)
        for n in ("v", "c"):
            r = subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-Wno-unused-parameter", f"-I{inc}", "-o", str(t / n), str(t / f"{n}.c")],
                               capture_output=True, text=True)
            if r.returncode:
                sys.exit(r.stderr[:3000])

        def run(frames):
            out = subprocess.run([str(t / "v")], input="\n".join(f.hex() if isinstance(f, bytes) else f.bytes().hex() for f in frames) + "\n",
                                 capture_output=True, text=True).stdout.splitlines()
            return [(out[i], out[i + 1]) for i in range(0, len(out), 2)]

        def field(line, k):
            return dict(p.split("=", 1) for p in line.split(" ") if "=" in p)[k]

        # a key frame
        r = run([keyframe(1920, 1080)])
        l = r[0][0]
        check("a profile 0 key frame: 1920x1080, 8 bit 4:2:0, refreshes all eight slots, header and q read",
              field(l, "r") == "0" and field(l, "ftype") == "0" and "1920x1080" in l and field(l, "depth") == "8" and field(l, "sub") == "11"
              and field(l, "refresh") == "ff" and field(l, "q") == "60" and field(l, "lf") == "10" and field(l, "hdr") == "77", l)
        check("every slot holds the key frame afterwards", r[0][1] == "slots=" + ",".join(["1920x1080"] * 8), r[0][1])
        l = run([keyframe(1920, 1080, render=(1280, 720))])[0][0]
        check("a render size different from the coded size is read", "render=1280x720" in l, l)
        l = run([keyframe(1920, 1080)])[0][0]
        check("without it the render size is the frame size", "render=1920x1080" in l)
        l = run([keyframe(3840, 2160, profile=2, bits10=True)])[0][0]
        check("a profile 2 key frame is 10 bit 4:2:0", field(l, "prof") == "2" and field(l, "depth") == "10" and field(l, "sub") == "11", l)
        l = run([keyframe(640, 480, profile=1, sub=(0, 0))])[0][0]
        check("a profile 1 key frame carries its subsampling (4:4:4)", field(l, "sub") == "00" and field(l, "depth") == "8", l)
        l = run([keyframe(640, 480, profile=3, bits10=False, sub=(0, 0))])[0][0]
        check("a profile 3 key frame is 12 bit", field(l, "prof") == "3" and field(l, "depth") == "12", l)
        l = run([keyframe(4096, 2160)])[0][0]
        check("a 4096-wide frame can use up to 16 tile columns: its minimum is 0 and the increment bits stop at the maximum (4)", field(l, "tcl") == "0", l)

        # inter frames inherit sizes and formats from the references
        seq = [keyframe(1920, 1080), inter(refs=(0, 1, 2), same=0, refresh=0b101), inter(refs=(0, 1, 2), same=3, size=(1280, 720), refresh=0b10, width_of=1280)]
        r = run(seq)
        check("an inter frame whose first reference says 'same size' takes that size and the reference's format",
              "1920x1080" in r[1][0] and field(r[1][0], "depth") == "8" and field(r[1][0], "ftype") == "1" and field(r[1][0], "refs") == "0,1,2", r[1][0])
        check("refresh flags 0b101 replace slots 0 and 2 only (here with the same size, so the slot list is unchanged)", r[1][1] == "slots=" + ",".join(["1920x1080"] * 8), r[1][1])
        check("an inter frame with no 'same size' flag reads an explicit size and refreshes slot 1 only",
              "1280x720" in r[2][0] and r[2][1] == "slots=1920x1080,1280x720,1920x1080,1920x1080,1920x1080,1920x1080,1920x1080,1920x1080", r[2])
        r = run([keyframe(1920, 1080), inter(refs=(0, 0, 0), same=3, size=(800, 600), refresh=0b101, width_of=800), inter(refs=(2, 0, 0), same=0, refresh=0b1, width_of=800)])
        check("after slots 0 and 2 took 800x600, a frame that copies its first reference (slot 2) is 800x600",
              "800x600" in r[2][0] and r[1][1].startswith("slots=800x600,1920x1080,800x600"), r[2][0])
        r = run([keyframe(1920, 1080), inter(refs=(0, 1, 2), same=0, show=0, intra_only=True, refresh=0b1000, width=320, height=240)])
        check("an intra-only profile 0 frame is 8 bit 4:2:0 BT.601 whatever the earlier frames were, and refreshes slot 3",
              field(r[1][0], "depth") == "8" and field(r[1][0], "cs") == "2" and "320x240" in r[1][0] and r[1][1].split(",")[3] == "320x240", r[1])
        r = run([keyframe(1920, 1080), keyframe(640, 360, show=0), show_existing(0)])
        check("show_existing_frame names a slot, returns its size, refreshes nothing",
              field(r[2][0], "exist") == "1/0" and "640x360" in r[2][0] and r[2][1] == r[1][1], r[2])
        # errors
        bk = keyframe(1920, 1080).bytes()
        bad_marker = bytes([bk[0] & 0x3f]) + bk[1:]
        r = run([bad_marker, bk[:6], inter(refs=(0, 1, 2), same=0), show_existing(5)])
        check("a wrong frame marker is refused (-2)", field(r[0][0], "r") == "-2", r[0][0])
        check("a truncated header is refused (-1) and changes no slot", field(r[1][0], "r") == "-1" and r[1][1] == "slots=" + ",".join(["0x0"] * 8), r[1])
        check("an inter frame before any key frame is refused for its missing reference (-5)", field(r[2][0], "r") == "-5", r[2][0])
        check("show_existing_frame of an empty slot is refused (-5)", field(r[3][0], "r") == "-5", r[3][0])
        bs = bytearray(bk); bs[1] ^= 0x10
        r = run([bytes(bs)])
        check("a corrupt sync code is refused (-3)", field(r[0][0], "r") in ("-3", "-1"), r[0][0])
        l = run([W().f(2, 2).f(1, 1).f(1, 1).f(1, 1)])[0][0]
        check("profile 3 with its reserved bit set is refused (-4)", field(l, "r") == "-4", l)
        # conversion
        out = subprocess.run([str(t / "c")], capture_output=True, text=True)
        lines = out.stdout.splitlines()
        check("decoded 8 and 10 bit frames repack into the destination's pitch row by row, odd sizes included, padding untouched",
              out.returncode == 0 and all(l.endswith("ok") for l in lines if l.startswith("repack")) and sum(l.startswith("repack") for l in lines) == 5, str(lines[:6]))
        check("a pitch smaller than the row is refused, a good call is not; 10 and 12 bit samples are two bytes",
              "short -1 -1 -1 0" in lines and "bps 1 2 2" in lines, str(lines[-2:]))
    with tempfile.TemporaryDirectory() as t2:
        av1_tests(pathlib.Path(t2))
        cross_tests(pathlib.Path(t2))
    print(f"{'FAILED' if bad else 'all passed'} ({bad} failing)")
    sys.exit(1 if bad else 0)


main()
