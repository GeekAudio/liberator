#!/usr/bin/env python3
"""Hostile parameter sets and slice headers for the H.264 and H.265 parsers (video/nmx_h264.h, video/nmx_hevc.h): every syntax element that sizes a buffer, a shift
or a copy is out of range in turn, in streams that are otherwise valid, and the parser must refuse the set (a valid control of each kind must still parse). Before the
checks existed, values were narrowed to a byte before they were compared (256 became 0), shifts took unbounded counts, and a conformance window could leave no picture.
  usage: test_nal_ranges.py [--old]   (--old: the headers of the revision before the checks; the arms must fail there)
"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
BEFORE = "dfda372"
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


class W:
    def __init__(s): s.b = []
    def u(s, n, v): s.b += [(v >> (n - 1 - i)) & 1 for i in range(n)]
    def ue(s, v):
        v += 1; n = v.bit_length(); s.b += [0] * (n - 1); s.u(n, v)
    def se(s, v): s.ue(2 * v - 1 if v > 0 else -2 * v)
    def done(s):
        s.b += [1]
        while len(s.b) % 8: s.b.append(0)
        return bytes(int("".join(map(str, s.b[i:i + 8])), 2) for i in range(0, len(s.b), 8)).hex()


def h264_sps(**o):
    d = dict(profile=100, sps_id=0, chroma=1, bd_l=0, bd_c=0, log2_fn=0, poc_type=0, log2_poc=0, cycle=0, refs=1, w=19, h=14, crop=None)
    d.update(o); w = W()
    w.u(8, d["profile"]); w.u(8, 0); w.u(8, 30); w.ue(d["sps_id"]); w.ue(d["chroma"]); w.ue(d["bd_l"]); w.ue(d["bd_c"]); w.u(1, 0); w.u(1, 0)
    w.ue(d["log2_fn"]); w.ue(d["poc_type"])
    if d["poc_type"] == 0: w.ue(d["log2_poc"])
    elif d["poc_type"] == 1:
        w.u(1, 0); w.se(0); w.se(0); w.ue(d["cycle"])
        for _ in range(min(d["cycle"], 300)): w.se(1)
    w.ue(d["refs"]); w.u(1, 0); w.ue(d["w"]); w.ue(d["h"]); w.u(1, 1); w.u(1, 1)
    if d["crop"]: w.u(1, 1); [w.ue(x) for x in d["crop"]]
    else: w.u(1, 0)
    w.u(1, 0)
    return w.done()


def h264_pps(**o):
    d = dict(pps_id=0, sps_id=0, l0=0, l1=0); d.update(o); w = W()
    w.ue(d["pps_id"]); w.ue(d["sps_id"]); w.u(1, 1); w.u(1, 0); w.ue(0); w.ue(d["l0"]); w.ue(d["l1"]); w.u(1, 0); w.u(2, 0); w.se(0); w.se(0); w.se(0)
    w.u(1, 1); w.u(1, 0); w.u(1, 0)
    return w.done()


def ptl(w):
    w.u(2, 0); w.u(1, 0); w.u(5, 1); w.u(32, 0x60000000); w.u(4, 8); w.u(43, 0); w.u(1, 0); w.u(8, 93)


def hevc_vps(**o):
    d = dict(dpb=4, reorder=2); d.update(o); w = W()
    w.u(4, 0); w.u(1, 1); w.u(1, 1); w.u(6, 0); w.u(3, 0); w.u(1, 1); w.u(16, 0xffff); ptl(w); w.u(1, 1); w.ue(d["dpb"]); w.ue(d["reorder"]); w.ue(0)
    return w.done()


def hevc_sps(**o):
    d = dict(sps_id=0, chroma=1, w=48, h=48, conf=None, bd_l=0, bd_c=0, log2_poc=4, dpb=4, reorder=2, min_cb=0, diff_cb=1, min_tb=0, diff_tb=2, th=1, pcm=None, rps=None, nlt=None)
    d.update(o); w = W()
    w.u(4, 0); w.u(3, 0); w.u(1, 1); ptl(w); w.ue(d["sps_id"]); w.ue(d["chroma"])
    if d["chroma"] == 3: w.u(1, 0)
    w.ue(d["w"]); w.ue(d["h"])
    if d["conf"]: w.u(1, 1); [w.ue(x) for x in d["conf"]]
    else: w.u(1, 0)
    w.ue(d["bd_l"]); w.ue(d["bd_c"]); w.ue(d["log2_poc"]); w.u(1, 1); w.ue(d["dpb"]); w.ue(d["reorder"]); w.ue(0)
    w.ue(d["min_cb"]); w.ue(d["diff_cb"]); w.ue(d["min_tb"]); w.ue(d["diff_tb"]); w.ue(d["th"]); w.ue(d["th"])
    w.u(1, 0); w.u(1, 0); w.u(1, 0)
    if d["pcm"]: w.u(1, 1); w.u(4, 7); w.u(4, 7); w.ue(d["pcm"][0]); w.ue(d["pcm"][1]); w.u(1, 0)
    else: w.u(1, 0)
    if d["rps"] is None: w.ue(0)
    else: d["rps"](w)
    if d["nlt"] is None: w.u(1, 0)
    else: w.u(1, 1); w.ue(d["nlt"])
    w.u(1, 0); w.u(1, 0); w.u(1, 0)
    return w.done()


def hevc_pps(**o):
    d = dict(pps_id=0, sps_id=0, l0=0, l1=0, depth=None, tiles=None, merge=0, ext=0); d.update(o); w = W()
    w.ue(d["pps_id"]); w.ue(d["sps_id"]); w.u(1, 0); w.u(1, 0); w.u(3, 0); w.u(1, 0); w.u(1, 0); w.ue(d["l0"]); w.ue(d["l1"]); w.se(0); w.u(1, 0); w.u(1, 0)
    if d["depth"] is None: w.u(1, 0)
    else: w.u(1, 1); w.ue(d["depth"])
    w.se(0); w.se(0); w.u(1, 0); w.u(1, 0); w.u(1, 0); w.u(1, 0)
    if d["tiles"]: w.u(1, 1); w.u(1, 0); w.ue(d["tiles"][0]); w.ue(d["tiles"][1]); w.u(1, 1); w.u(1, 1)
    else: w.u(1, 0); w.u(1, 0)
    w.u(1, 1); w.u(1, 0); w.u(1, 0); w.u(1, 0); w.ue(d["merge"]); w.u(1, 0); w.u(1, d["ext"])
    return w.done()


def hevc_slice(addr, bits=4):
    w = W(); w.u(1, 0); w.ue(0); w.u(bits, addr); w.ue(2)
    return w.done()


def two_rps(first_delta=0, abs_delta=0):
    def f(w):
        w.ue(2)
        w.ue(1); w.ue(0); w.ue(first_delta); w.u(1, 1)          # set 0: one negative picture
        w.u(1, 1); w.u(1, 0); w.ue(abs_delta); w.u(1, 1); w.u(1, 1)    # set 1: inter-predicted from set 0
    return f


C = r'''
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "nmx_hevc.h"
static struct nmx_h264_sps hs[NMX_H264_MAX_SPS]; static struct nmx_h264_pps hp[NMX_H264_MAX_PPS];
static struct nmx_hevc_sps es[NMX_HEVC_MAX_SPS]; static struct nmx_hevc_pps ep[NMX_HEVC_MAX_PPS];
static int unhex(const char *s, uint8_t *o) { int n = 0; for (; s[0] && s[1] && s[0] != '\n'; s += 2) { unsigned v; sscanf(s, "%2x", &v); o[n++] = (uint8_t)v; } return n; }
int main(void) {
    static char line[1 << 16]; static uint8_t b[1 << 15];
    while (fgets(line, sizeof line, stdin)) {
        char k[16]; int off, n, rc = 0;
        sscanf(line, "%15s%n", k, &off); n = unhex(line + off + 1, b);
        if (!strcmp(k, "H264SPS")) { struct nmx_h264_sps s; rc = nmx_h264_parse_sps(b, n, &s, 0, 0); if (!rc) hs[s.id] = s; }
        else if (!strcmp(k, "H264PPS")) { struct nmx_h264_pps p; rc = nmx_h264_parse_pps(b, n, hs, &p, 0, 0); if (!rc) hp[p.id] = p; }
        else if (!strcmp(k, "HEVCVPS")) { struct nmx_hevc_vps v; rc = nmx_hevc_parse_vps(b, n, &v, 0, 0); }
        else if (!strcmp(k, "HEVCSPS")) { static struct nmx_hevc_sps s; rc = nmx_hevc_parse_sps(b, n, &s, 0, 0); if (!rc) es[s.id] = s; }
        else if (!strcmp(k, "HEVCPPS")) { struct nmx_hevc_pps p; rc = nmx_hevc_parse_pps(b, n, es, &p, 0, 0); if (!rc) ep[p.id] = p; }
        else if (!strcmp(k, "HEVCSLICE")) { struct nmx_hevc_slice h; rc = nmx_hevc_parse_slice(b, n, 1, 0, es, ep, &h, 0, 0); }
        printf("%d\n", rc);
    }
    return 0;
}
'''


def main():
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        inc = ROOT / "video"
        if "--old" in sys.argv:
            inc = t / "old"; inc.mkdir()
            for f in ("nmx_h264.h", "nmx_hevc.h"):
                (inc / f).write_text(subprocess.run(["git", "-C", str(ROOT), "show", f"{BEFORE}:video/{f}"], capture_output=True, text=True).stdout)
        (t / "a.c").write_text(C)
        r = subprocess.run(["cc", "-O1", "-w", f"-I{inc}", f"-I{ROOT / 'video'}", "-o", str(t / "a"), str(t / "a.c")], capture_output=True, text=True)
        assert r.returncode == 0, r.stderr

        def rc(*lines):
            o = subprocess.run([str(t / "a")], input="\n".join(lines) + "\n", capture_output=True, text=True).stdout.split()
            return [int(x) for x in o]

        def refuses(name, *prep, line):
            r = rc(*prep, line)[-1]
            check(name, r != 0, f"rc={r}")

        def accepts(name, *prep, line):
            r = rc(*prep, line)[-1]
            check(name, r == 0, f"rc={r}")

        # ---- H.264
        accepts("control: a High profile 320x240 sequence parameter set parses", line="H264SPS " + h264_sps())
        S = "H264SPS " + h264_sps()
        refuses("H.264: log2_max_frame_num_minus4 13 (a shift of 17 bits and more) is refused", line="H264SPS " + h264_sps(log2_fn=13))
        refuses("H.264: log2_max_pic_order_cnt_lsb_minus4 13 is refused", line="H264SPS " + h264_sps(log2_poc=13))
        refuses("H.264: max_num_ref_frames 17 is refused", line="H264SPS " + h264_sps(refs=17))
        refuses("H.264: chroma_format_idc 4 is refused", line="H264SPS " + h264_sps(chroma=4))
        refuses("H.264: chroma_format_idc 257 (a byte narrowing makes it 1) is refused", line="H264SPS " + h264_sps(chroma=257))
        refuses("H.264: bit_depth_luma_minus8 7 is refused", line="H264SPS " + h264_sps(bd_l=7))
        refuses("H.264: bit_depth_chroma_minus8 264 (a byte narrowing makes it 8) is refused", line="H264SPS " + h264_sps(bd_c=264))
        refuses("H.264: num_ref_frames_in_pic_order_cnt_cycle 256 is refused", line="H264SPS " + h264_sps(poc_type=1, cycle=256))
        refuses("H.264: num_ref_frames_in_pic_order_cnt_cycle 257 (a byte narrowing makes it 1) is refused", line="H264SPS " + h264_sps(poc_type=1, cycle=257))
        refuses("H.264: seq_parameter_set_id 32 is refused", line="H264SPS " + h264_sps(sps_id=32))
        refuses("H.264: seq_parameter_set_id 256 (a byte narrowing makes it 0) is refused", line="H264SPS " + h264_sps(sps_id=256))
        refuses("H.264: a picture width of 2^31 macroblocks is refused", line="H264SPS " + h264_sps(w=2**31))
        refuses("H.264: a crop that wraps the cropped width below zero (left 100, right 100 on 320 samples) is refused", line="H264SPS " + h264_sps(crop=(100, 100, 0, 0)))
        refuses("H.264: a crop that leaves nothing (top 60, bottom 60 crop units on 240 rows) is refused", line="H264SPS " + h264_sps(crop=(0, 0, 60, 60)))
        refuses("H.264: a crop of 2^31 units is refused", line="H264SPS " + h264_sps(crop=(2**31, 0, 0, 0)))
        accepts("control: a one-sided crop that leaves a picture is accepted", line="H264SPS " + h264_sps(crop=(0, 0, 0, 4)))
        accepts("control: a picture parameter set that follows its sequence parameter set parses", S, line="H264PPS " + h264_pps())
        refuses("H.264: pic_parameter_set_id 256 (a byte narrowing makes it 0) is refused", S, line="H264PPS " + h264_pps(pps_id=256))
        refuses("H.264: the picture parameter set's seq_parameter_set_id 256 (makes it 0) is refused", S, line="H264PPS " + h264_pps(sps_id=256))
        refuses("H.264: num_ref_idx_l0_default_active_minus1 32 is refused", S, line="H264PPS " + h264_pps(l0=32))
        refuses("H.264: num_ref_idx_l1_default_active_minus1 288 (a byte narrowing makes it 32) is refused", S, line="H264PPS " + h264_pps(l1=288))

        # ---- H.265
        accepts("control: a Main 48x48 sequence parameter set parses", line="HEVCSPS " + hevc_sps())
        E = "HEVCSPS " + hevc_sps()
        accepts("control: a video parameter set parses", line="HEVCVPS " + hevc_vps())
        refuses("H.265: vps_max_dec_pic_buffering_minus1 16 (past the sixteen-picture buffer) is refused", line="HEVCVPS " + hevc_vps(dpb=16))
        refuses("H.265: sps_max_dec_pic_buffering_minus1 16 is refused", line="HEVCSPS " + hevc_sps(dpb=16))
        refuses("H.265: sps_max_num_reorder_pics 272 (a byte narrowing makes it 16) is refused", line="HEVCSPS " + hevc_sps(reorder=272))
        refuses("H.265: sps_seq_parameter_set_id 256 (makes it 0) is refused", line="HEVCSPS " + hevc_sps(sps_id=256))
        refuses("H.265: chroma_format_idc 4 is refused", line="HEVCSPS " + hevc_sps(chroma=4))
        refuses("H.265: bit_depth_luma_minus8 9 is refused", line="HEVCSPS " + hevc_sps(bd_l=9))
        refuses("H.265: log2_max_pic_order_cnt_lsb_minus4 13 (a shift of 17 bits and more) is refused", line="HEVCSPS " + hevc_sps(log2_poc=13))
        refuses("H.265: log2_max_pic_order_cnt_lsb_minus4 260 (a byte narrowing makes it 4) is refused", line="HEVCSPS " + hevc_sps(log2_poc=260))
        refuses("H.265: a picture width of 20000 samples is refused", line="HEVCSPS " + hevc_sps(w=20000))
        refuses("H.265: a picture height of 2^31 samples is refused", line="HEVCSPS " + hevc_sps(h=2**31))
        refuses("H.265: a conformance window that leaves no picture (left 12, right 12 on 48 samples) is refused", line="HEVCSPS " + hevc_sps(conf=(12, 12, 0, 0)))
        refuses("H.265: a conformance window of 2^31 units is refused", line="HEVCSPS " + hevc_sps(conf=(2**31, 0, 0, 0)))
        accepts("control: a window that leaves a picture (bottom 4) is accepted", line="HEVCSPS " + hevc_sps(conf=(0, 0, 0, 4)))
        refuses("H.265: log2_min_luma_coding_block_size_minus3 259 (a byte narrowing makes it 3 with a 64 sample block) is refused", line="HEVCSPS " + hevc_sps(min_cb=259, diff_cb=0))
        refuses("H.265: log2_diff_max_min_luma_coding_block_size 260 is refused", line="HEVCSPS " + hevc_sps(diff_cb=260))
        refuses("H.265: max_transform_hierarchy_depth_inter 5 is refused", line="HEVCSPS " + hevc_sps(th=5))
        refuses("H.265: log2_diff_max_min_pcm_luma_coding_block_size 3 is refused", line="HEVCSPS " + hevc_sps(pcm=(0, 3)))
        refuses("H.265: num_short_term_ref_pic_sets 65 is refused", line="HEVCSPS " + hevc_sps(rps=lambda w: w.ue(65)))
        refuses("H.265: num_short_term_ref_pic_sets 321 (a byte narrowing makes it 65) is refused", line="HEVCSPS " + hevc_sps(rps=lambda w: w.ue(321)))
        refuses("H.265: num_long_term_ref_pics_sps 33 is refused", line="HEVCSPS " + hevc_sps(nlt=33))
        accepts("control: two short-term sets, the second predicted from the first, parse", line="HEVCSPS " + hevc_sps(rps=two_rps()))
        refuses("H.265: abs_delta_rps_minus1 40000 in an inter-predicted set is refused", line="HEVCSPS " + hevc_sps(rps=two_rps(abs_delta=40000)))
        refuses("H.265: delta_poc_s0_minus1 40000 is refused", line="HEVCSPS " + hevc_sps(rps=two_rps(first_delta=40000)))
        accepts("control: a picture parameter set that follows its sequence parameter set parses", E, line="HEVCPPS " + hevc_pps())
        refuses("H.265: pps_pic_parameter_set_id 256 (makes it 0) is refused", E, line="HEVCPPS " + hevc_pps(pps_id=256))
        refuses("H.265: pps_pic_parameter_set_id 64 is refused", E, line="HEVCPPS " + hevc_pps(pps_id=64))
        refuses("H.265: pps_seq_parameter_set_id 272 (a byte narrowing makes it 16) is refused", E, line="HEVCPPS " + hevc_pps(sps_id=272))
        refuses("H.265: num_ref_idx_l0_default_active_minus1 15 is refused", E, line="HEVCPPS " + hevc_pps(l0=15))
        refuses("H.265: num_ref_idx_l1_default_active_minus1 270 (a byte narrowing makes it 14) is refused", E, line="HEVCPPS " + hevc_pps(l1=270))
        refuses("H.265: diff_cu_qp_delta_depth 4 is refused", E, line="HEVCPPS " + hevc_pps(depth=4))
        refuses("H.265: log2_parallel_merge_level_minus2 5 is refused", E, line="HEVCPPS " + hevc_pps(merge=5))
        refuses("H.265: a picture parameter set with pps_extension_present_flag (extensions that change decoding, not read) is refused", E, line="HEVCPPS " + hevc_pps(ext=1))
        refuses("H.265: num_tile_columns_minus1 256 (a byte narrowing makes it 0) is refused", E, line="HEVCPPS " + hevc_pps(tiles=(256, 0)))
        P = "HEVCPPS " + hevc_pps()
        r = rc(E, P, "HEVCSLICE " + hevc_slice(5))[-1]
        check("control: a slice segment at CTB address 5 of 9 gets past the address", r != -5, f"rc={r}")
        r = rc(E, P, "HEVCSLICE " + hevc_slice(12))[-1]
        check("H.265: slice_segment_address 12 in a picture of 9 coding tree blocks is refused (invalid, -5)", r == -5, f"rc={r}")
    if "--old" in sys.argv:
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    if bad:
        print(f"{bad} failing"); sys.exit(1)
    print("all passed")


main()
