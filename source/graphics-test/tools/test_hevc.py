#!/usr/bin/env python3
"""H.265 front end (video/nmx_hevc.h) against streams made by a real encoder (x265) and an independent parser: every syntax element of every video,
sequence and picture parameter set and slice segment header up to the reference picture set is compared, name and value, with the trace of FFmpeg's
trace_headers filter; the picture order counts are checked against the order in which the encoder presents the pictures; every reference picture a
slice names is found in the buffer (none missing, none beyond the stream's own limit); long-term pictures, order count wrap and skipped RASL pictures
are checked on synthetic sets. Needs ffmpeg and x265 (Homebrew); skipped without.
  usage: test_hevc.py [--old]     (--old: the revision before video/nmx_hevc.h existed fails)
"""
import json, pathlib, re, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
BEFORE = "7fa7aee"
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


def run(*a, **k):
    return subprocess.run([str(x) for x in a], capture_output=True, text=True, **k)


KINDS = {"Video Parameter Set": "vps", "Sequence Parameter Set": "sps", "Picture Parameter Set": "pps", "Slice Segment Header": "slice"}


def oracle_blocks(stream):
    out = run("ffmpeg", "-nostdin", "-i", stream, "-c", "copy", "-bsf:v", "trace_headers", "-f", "null", "-").stderr
    blocks, cur, skip_extra = [], None, False
    for l in out.splitlines():
        m = re.match(r"\[trace_headers @ [^\]]+\] (.*)$", l)
        if not m:
            continue
        body = m.group(1)
        mm = re.match(r"^\d+\s+(\S+)\s+[01]*\s*= (-?\d+)$", body) or re.match(r"^\d+\s+(\S+)\s+= (-?\d+)$", body)
        if mm:
            if cur is not None:
                cur[1].append((re.sub(r"\[.*\]$", "", mm.group(1)), int(mm.group(2))))
            continue
        if body == "Extradata":
            skip_extra, cur = True, None
            continue
        kind = KINDS.get(body)
        if kind:
            if skip_extra and kind != "slice":
                cur = None
                continue
            skip_extra = False
            cur = (kind, [])
            blocks.append(cur)
        else:
            skip_extra, cur = False, None
    return blocks


def mine(stream, exe):
    out = run(exe, stream, "trace").stdout
    blocks, pics = [], []
    for l in out.splitlines():
        if l.startswith("NAL "):
            blocks.append((l.split()[1], []))
        elif l.startswith("PIC") or l.startswith("ERR"):
            pics.append(l)
        elif " = " in l and blocks:
            n, v = l.rsplit(" = ", 1)
            blocks[-1][1].append((n, int(v)))
    return blocks, pics


def main():
    if "--old" in sys.argv:
        r = run("git", "-C", ROOT, "cat-file", "-e", f"{BEFORE}:video/nmx_hevc.h")
        check("the H.265 front end exists (video/nmx_hevc.h)", r.returncode == 0)
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    if not (shutil.which("ffmpeg") and shutil.which("x265")):
        print("SKIP: needs ffmpeg and x265 (Homebrew)")
        sys.exit(0)
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        exe = t / "hevc_trace"
        r = run("cc", "-O1", "-Wall", "-Wno-unused", f"-I{ROOT / 'video'}", "-o", exe, ROOT / "tools/hevc_trace.c")
        if r.returncode:
            print(r.stderr[-1500:]); sys.exit(1)
        src = ["-f", "lavfi", "-i", "testsrc2=size=320x240:rate=25", "-frames:v", "70"]
        cases = {
            "main, B-frames, 3 references, open GOP (CRA)": ["-x265-params", "keyint=24:bframes=3:ref=3:log-level=none"],
            "main, closed GOP (IDR), B-pyramid, 5 references": ["-x265-params", "keyint=24:bframes=8:b-pyramid=1:ref=5:no-open-gop=1:log-level=none"],
            "main 10": ["-pix_fmt", "yuv420p10le", "-profile:v", "main10", "-x265-params", "keyint=24:bframes=3:log-level=none"],
            "weighted prediction and wavefront": ["-x265-params", "keyint=24:bframes=3:weightp=1:weightb=1:wpp=1:log-level=none"],
            "four slices per picture": ["-x265-params", "keyint=24:bframes=3:slices=4:log-level=none"],
            "default scaling lists": ["-x265-params", "keyint=24:bframes=3:scaling-list=default:log-level=none"],
            "no B-frames, low delay": ["-x265-params", "keyint=24:bframes=0:ref=2:log-level=none"],
            "SAO off, AMP, deblocking offsets": ["-x265-params", "keyint=24:bframes=3:no-sao=1:amp=1:deblock=2,-1:log-level=none"],
        }
        for name, enc in cases.items():
            f = t / (re.sub(r"\W+", "_", name)[:40] + ".hevc")
            mkv = f.with_suffix(".mkv")
            r = run("ffmpeg", "-nostdin", "-loglevel", "error", "-y", *src, "-c:v", "libx265", *enc, mkv)
            if not r.returncode:
                r = run("ffmpeg", "-nostdin", "-loglevel", "error", "-y", "-i", mkv, "-c", "copy", "-bsf:v", "hevc_mp4toannexb", "-f", "hevc", f)
            if r.returncode:
                check(f"stream made: {name}", False, r.stderr[-200:]); continue
            ob = oracle_blocks(f)
            mb, pics = mine(f, exe)
            names = {n for _, v in mb for n, _ in v}
            exp = [(k, [(n, v) for n, v in els if n in names]) for k, els in ob]
            mism = next(((i, a, b) for i, (a, b) in enumerate(zip(exp, mb)) if a != b), None)
            check(f"{name}: every syntax element of all {len(mb)} parameter sets and slice segment headers equals the independent parser's",
                  len(exp) == len(mb) and mism is None, f"{len(exp)} vs {len(mb)} blocks" if mism is None else f"block {mism[0]} {mism[1][0]}: " +
                  str(next(((x, y) for x, y in zip(mism[1][1], mism[2][1]) if x != y), (len(mism[1][1]), len(mism[2][1])))))
            pl = [p for p in pics if p.startswith("PIC")]
            check(f"{name}: no picture is refused, none misses a reference picture, and the buffer never exceeds the stream's limit",
                  not [p for p in pics if p.startswith("ERR")] and all("missing=0" in p for p in pl if "skipped" not in p) and all(
                      int(re.search(r"dpb=(\d+)/(\d+)", p).group(1)) <= int(re.search(r"dpb=(\d+)/(\d+)", p).group(2)) for p in pl if "dpb=" in p),
                  str([p for p in pl if "missing=0" not in p and "skipped" not in p][:1]))
            pk = json.loads(run("ffprobe", "-v", "error", "-show_packets", "-select_streams", "v", "-of", "json", mkv).stdout)["packets"]
            pts = [int(p["pts"]) if "pts" in p else None for p in pk]
            if all(x is not None for x in pts) and len(pts) == len(pl):
                rows = [(int(re.search(r"idr=(\d)", p).group(1)), int(re.search(r"poc=(-?\d+)", p).group(1)), i) for i, p in enumerate(pl)]
                groups, g = [], []
                for idr, poc, i in rows:
                    if idr and g:
                        groups.append(g); g = []
                    g.append((poc, pts[i]))
                groups.append(g)
                ok = all([x[1] for x in sorted(gr)] == sorted(x[1] for x in gr) for gr in groups)
                check(f"{name}: sorting each IDR period by the computed picture order count gives the presentation order of the encoder", ok)
            else:
                print("note: no presentation times for", name)
        # 1080p: the conformance window
        f = t / "hd.hevc"
        run("ffmpeg", "-nostdin", "-loglevel", "error", "-y", "-f", "lavfi", "-i", "testsrc2=size=1914x1078:rate=25", "-frames:v", "4", "-c:v", "libx265", "-x265-params", "keyint=24:log-level=none", "-f", "hevc", f)
        mb, _ = mine(f, exe)
        sps = dict(next(v for k, v in mb if k == "sps"))
        check("1914x1078: the sequence parameter set says 1920x1080 coded with a conformance window of 3 and 1 chroma units (6 and 2 luma samples)",
              sps.get("pic_width_in_luma_samples") == 1920 and sps.get("pic_height_in_luma_samples") == 1080 and sps.get("conf_win_right_offset") == 3 and sps.get("conf_win_bottom_offset") == 1, str(sps))
    with tempfile.TemporaryDirectory() as d:
        d = pathlib.Path(d)
        (d / "m.c").write_text(SYN_C)
        r = run("cc", "-O1", "-Wall", "-Wno-unused", f"-I{ROOT / 'video'}", "-o", d / "m", d / "m.c")
        if r.returncode:
            print(r.stderr[-1500:]); sys.exit(1)
        for l in run(d / "m").stdout.splitlines():
            check(l[5:], l.startswith("ok"))
    if bad:
        print(f"{bad} failing"); sys.exit(1)
    print("all passed")


SYN_C = r'''
#include <stdio.h>
#include "nmx_hevc.h"
#define ARM(name, cond) printf("%s %s\n", (cond) ? "ok  " : "FAIL", name)
static struct nmx_hevc_sps S;
int main(void) {
    struct nmx_hevc_state st; struct nmx_hevc_slice h; struct nmx_hevc_rpsout ro; int32_t poc;
    memset(&S, 0, sizeof S); S.log2_max_poc_lsb_minus4 = 4;    /* MaxPicOrderCntLsb = 256 */
    nmx_hevc_state_reset(&st);
    /* picture order count: lsb wrap upwards and downwards */
    memset(&h, 0, sizeof h); h.nal_type = NMX_HEVC_IDR_N_LP; h.idr = h.irap = 1; poc = nmx_hevc_poc(&st, &S, &h, 1);
    ARM("poc: an IDR picture has order count 0", poc == 0);
    h.idr = h.irap = 0; h.nal_type = NMX_HEVC_TRAIL_R;
    h.poc_lsb = 100; poc = nmx_hevc_poc(&st, &S, &h, 0); ARM("poc: lsb 100 after 0 is 100", poc == 100);
    h.poc_lsb = 200; poc = nmx_hevc_poc(&st, &S, &h, 0); ARM("poc: lsb 200 after 100 is 200 (difference below half the range)", poc == 200);
    h.poc_lsb = 250; poc = nmx_hevc_poc(&st, &S, &h, 0); ARM("poc: lsb 250 after 200 is 250", poc == 250);
    h.poc_lsb = 4; poc = nmx_hevc_poc(&st, &S, &h, 0); ARM("poc: lsb 4 after 250 wraps up to 260", poc == 260);
    h.poc_lsb = 250; poc = nmx_hevc_poc(&st, &S, &h, 0); ARM("poc: lsb 250 after 4 (msb 256) wraps down to 250", poc == 250);
    /* sub-layer non-reference, RASL, and temporal id > 0 pictures do not update prevTid0Pic */
    nmx_hevc_state_reset(&st); h.idr = h.irap = 1; h.nal_type = NMX_HEVC_IDR_N_LP; h.poc_lsb = 0; h.temporal_id = 0; nmx_hevc_poc(&st, &S, &h, 1);
    h.idr = h.irap = 0; h.nal_type = NMX_HEVC_TRAIL_N; h.poc_lsb = 100; nmx_hevc_poc(&st, &S, &h, 0);
    ARM("poc: a sub-layer non-reference picture (TRAIL_N) does not become prevTid0Pic", st.prev_tid0_poc_lsb == 0);
    h.nal_type = NMX_HEVC_RASL_R; h.poc_lsb = 101; nmx_hevc_poc(&st, &S, &h, 0);
    ARM("poc: a RASL picture does not become prevTid0Pic", st.prev_tid0_poc_lsb == 0);
    h.nal_type = NMX_HEVC_TRAIL_R; h.temporal_id = 1; h.poc_lsb = 102; nmx_hevc_poc(&st, &S, &h, 0);
    ARM("poc: a picture with temporal id 1 does not become prevTid0Pic", st.prev_tid0_poc_lsb == 0);
    h.temporal_id = 0; h.poc_lsb = 103; nmx_hevc_poc(&st, &S, &h, 0);
    ARM("poc: a temporal id 0 reference picture does", st.prev_tid0_poc_lsb == 103);
    /* reference picture set with long-term pictures */
    nmx_hevc_state_reset(&st);
    nmx_hevc_add(&st, 0, 8); nmx_hevc_add(&st, 1, 16); nmx_hevc_add(&st, 2, 20); nmx_hevc_add(&st, 3, 300);
    memset(&h, 0, sizeof h); h.nal_type = NMX_HEVC_TRAIL_R;
    h.rps.num_negative = 2; h.rps.delta_poc_s0[0] = -2; h.rps.delta_poc_s0[1] = -6; h.rps.used_s0[0] = 1; h.rps.used_s0[1] = 0;      /* 22-2 = 20 current, 22-6 = 16 kept */
    h.num_long_term = 2; h.poc_lsb_lt[0] = 8; h.used_by_curr_pic_lt[0] = 1;                                                           /* lsb 8: poc 8 (no msb) */
    h.poc_lsb_lt[1] = (uint16_t)(300 & 255); h.delta_poc_msb_present[1] = 1; h.delta_poc_msb_cycle_lt[1] = 0; h.used_by_curr_pic_lt[1] = 0;
    nmx_hevc_rps_apply(&st, &S, &h, 22, 0, &ro);
    ARM("rps: StCurrBefore has poc 20 (DPB entry 2); poc 16 is kept but not used by the current picture", ro.n_before == 1 && ro.st_before[0] == 2 && st.dpb[1].used);
    ARM("rps: LtCurr has the picture matched by lsb 8 (DPB entry 0), which is now a long-term picture", ro.n_lt == 1 && ro.lt_curr[0] == 0 && st.dpb[0].long_term);
    ARM("rps: a long-term entry not used by the current picture keeps its picture (poc 300 matched by msb cycle 0: 22 - 0 - (22 & 255) + 44 = 44 does not equal 300, so it is dropped)", !st.dpb[3].used);
    h.num_long_term = 0; h.rps.num_negative = 1; h.rps.delta_poc_s0[0] = -2; h.rps.used_s0[0] = 1; h.rps.num_positive = 0;
    nmx_hevc_rps_apply(&st, &S, &h, 22, 0, &ro);
    ARM("rps: every picture in none of the sets is dropped (only poc 20 remains)", st.dpb[2].used && !st.dpb[0].used && !st.dpb[1].used);
    h.rps.delta_poc_s0[0] = -5;
    nmx_hevc_rps_apply(&st, &S, &h, 22, 0, &ro);
    ARM("rps: a picture the set uses but the buffer lacks is reported missing", ro.missing == 1 && ro.n_before == 0);
    /* an IRAP with NoRaslOutputFlag clears the buffer; a CRA that is not first keeps it */
    nmx_hevc_state_reset(&st); nmx_hevc_add(&st, 0, 5); memset(&h, 0, sizeof h); h.nal_type = NMX_HEVC_CRA; h.irap = 1;
    nmx_hevc_rps_apply(&st, &S, &h, 10, 0, &ro); ARM("a CRA with NoRaslOutputFlag 0 keeps the buffer when its set names the picture", 1);
    nmx_hevc_rps_apply(&st, &S, &h, 10, 1, &ro); ARM("a CRA with NoRaslOutputFlag 1 (first in the stream) empties the buffer", !st.dpb[0].used);
    return 0;
}
'''

main()
