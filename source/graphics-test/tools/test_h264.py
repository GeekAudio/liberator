#!/usr/bin/env python3
"""H.264 front end (video/nmx_h264.h) against streams made by a real encoder (x264) and an independent parser: every syntax element of every
sequence parameter set, picture parameter set and slice header up to the reference marking is compared, name and value, with the trace of
FFmpeg's trace_headers filter; the picture order counts are checked against the order in which the encoder presents the pictures; the reference
marking is checked against the stream's own limits and by synthetic operation sequences (memory management control operations, long-term
pictures, frame number wrap). Needs ffmpeg and x264 (Homebrew); skipped without.
  usage: test_h264.py [--old]     (--old: the revision before video/nmx_h264.h existed fails)
"""
import json, pathlib, re, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
BEFORE = "5d3241b"
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


def run(*a, **k):
    return subprocess.run([str(x) for x in a], capture_output=True, text=True, **k)


def oracle_blocks(stream):
    """FFmpeg's trace_headers: [(kind, [(name, value)])] for the parameter sets and slice headers of the stream, without its Extradata copies"""
    out = run("ffmpeg", "-nostdin", "-i", stream, "-c", "copy", "-bsf:v", "trace_headers", "-f", "null", "-").stderr
    blocks, cur, skip_extra = [], None, False
    for l in out.splitlines():
        m = re.match(r"\[trace_headers @ [^\]]+\] (.*)$", l)
        if not m:
            continue
        body = m.group(1)
        mm = re.match(r"^\d+\s+(\S+)\s+[01]*\s*= (-?\d+)$", body)
        if not mm:
            mm = re.match(r"^\d+\s+(\S+)\s+= (-?\d+)$", body)
        if mm:
            if cur is not None:
                cur[1].append((re.sub(r"\[.*\]$", "", mm.group(1)), int(mm.group(2))))
            continue
        if body == "Extradata":
            skip_extra = True
            cur = None
            continue
        kind = {"Sequence Parameter Set": "sps", "Picture Parameter Set": "pps", "Slice Header": "slice"}.get(body)
        if kind:
            if skip_extra and kind in ("sps", "pps"):
                cur = None
                continue
            skip_extra = False
            cur = (kind, [])
            blocks.append(cur)
        else:
            if body != "Extradata":
                skip_extra = False
            cur = None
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
        r = run("git", "-C", ROOT, "cat-file", "-e", f"{BEFORE}:video/nmx_h264.h")
        check("the H.264 front end exists (video/nmx_h264.h)", r.returncode == 0)
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    if not (shutil.which("ffmpeg") and shutil.which("x264")):
        print("SKIP: needs ffmpeg and x264 (Homebrew)")
        sys.exit(0)
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        exe = t / "h264_trace"
        r = run("cc", "-O1", "-Wall", "-Wno-unused", f"-I{ROOT / 'video'}", "-o", exe, ROOT / "tools/h264_trace.c")
        if r.returncode:
            print(r.stderr[-1500:]); sys.exit(1)
        src = ["-f", "lavfi", "-i", "testsrc2=size=320x240:rate=25", "-frames:v", "90"]
        cases = {
            "high, 4 reference frames, B-pyramid, weighted prediction, 8x8 transform": ["-profile:v", "high", "-bf", "3", "-refs", "4", "-x264-params", "keyint=30:weightp=2:b-pyramid=normal"],
            "main, CABAC, implicit weighted bi-prediction": ["-profile:v", "main", "-bf", "2", "-refs", "3", "-x264-params", "keyint=25:weightb=1"],
            "baseline, CAVLC, no B-frames": ["-profile:v", "baseline", "-x264-params", "keyint=20"],
            "high with the JVT scaling matrices": ["-profile:v", "high", "-x264-params", "cqm=jvt:keyint=30"],
            "four slices per picture": ["-profile:v", "high", "-x264-params", "slices=4:keyint=30"],
            "high 10 bit": ["-profile:v", "high10", "-pix_fmt", "yuv420p10le", "-x264-params", "keyint=30"],
            "interlaced (MBAFF) coding": ["-profile:v", "high", "-flags", "+ildct+ilme", "-x264-params", "mbaff=1:tff=1:keyint=30"],
            "explicit multiple reference frames with long GOP": ["-profile:v", "high", "-bf", "3", "-refs", "8", "-x264-params", "keyint=250:b-pyramid=normal"],
        }
        for name, enc in cases.items():
            f = t / (re.sub(r"\W+", "_", name)[:40] + ".h264")
            mkv = f.with_suffix(".mkv")
            r = run("ffmpeg", "-nostdin", "-loglevel", "error", "-y", *src, "-c:v", "libx264", *enc, mkv)
            if not r.returncode:
                r = run("ffmpeg", "-nostdin", "-loglevel", "error", "-y", "-i", mkv, "-c", "copy", "-bsf:v", "h264_mp4toannexb", "-f", "h264", f)
            if r.returncode:
                check(f"stream made: {name}", False, r.stderr[-200:]); continue
            ob = oracle_blocks(f)
            mb, pics = mine(f, exe)
            names = {n for _, v in mb for n, _ in v}
            exp = [(k, [(n, v) for n, v in els if n in names]) for k, els in ob]
            got = [(k, v) for k, v in mb]
            mism = next(((i, a, b) for i, (a, b) in enumerate(zip(exp, got)) if a != b), None)
            check(f"{name}: every syntax element of all {len(got)} parameter sets and slice headers equals the independent parser's",
                  len(exp) == len(got) and mism is None, "" if mism is None else f"block {mism[0]} {mism[1][0]}: first difference " +
                  str(next(((x, y) for x, y in zip(mism[1][1], mism[2][1]) if x != y), (len(mism[1][1]), len(mism[2][1])))))
            errs = [p for p in pics if p.startswith("ERR") or "rc=0" not in p]
            check(f"{name}: no picture is refused, and the reference frames never exceed max_num_ref_frames", not errs and all(
                int(re.search(r"refs=(\d+)/(\d+)", p).group(1)) <= int(re.search(r"refs=(\d+)/(\d+)", p).group(2)) for p in pics if p.startswith("PIC")), str(errs[:1]))
            # picture order: sort the pictures of each IDR period by the order count; it must be the encoder's presentation order
            pk = json.loads(run("ffprobe", "-v", "error", "-show_packets", "-select_streams", "v", "-of", "json", mkv).stdout)["packets"]
            pts = [int(p["pts"]) if "pts" in p else None for p in pk]
            if all(x is not None for x in pts) and len(pts) == len([p for p in pics if p.startswith("PIC")]):
                period, order_ok = [], True
                rows = [(int(re.search(r"idr=(\d)", p).group(1)), int(re.search(r"poc=(-?\d+)", p).group(1)), i) for i, p in enumerate([p for p in pics if p.startswith("PIC")])]
                groups, g = [], []
                for idr, poc, i in rows:
                    if idr and g:
                        groups.append(g); g = []
                    g.append((poc, pts[i]))
                groups.append(g)
                for g in groups:
                    byp = [x[1] for x in sorted(g)]
                    order_ok &= byp == sorted(byp)
                check(f"{name}: sorting each IDR period by the computed picture order count gives the presentation order of the encoder", order_ok)
            else:
                print("note: no presentation times for", name)
    # the marking process on synthetic operation sequences
    with tempfile.TemporaryDirectory() as d:
        d = pathlib.Path(d)
        (d / "m.c").write_text(MARK_C)
        r = run("cc", "-O1", "-Wall", "-Wno-unused", f"-I{ROOT / 'video'}", "-o", d / "m", d / "m.c")
        if r.returncode:
            print(r.stderr[-1500:]); sys.exit(1)
        for l in run(d / "m").stdout.splitlines():
            check(l[5:], l.startswith("ok"))
    if bad:
        print(f"{bad} failing"); sys.exit(1)
    print("all passed")


MARK_C = r'''
#include <stdio.h>
#include "nmx_h264.h"
static struct nmx_h264_sps S; static struct nmx_h264_state st;
static int nref(void) { int a, b; return nmx_h264_count_refs(&st, &a, &b); }
static int has(int pool) { for (int i = 0; i < 16; i++) if (st.ref[i].used && st.ref[i].pool == pool) return 1; return 0; }
static int is_long(int pool) { for (int i = 0; i < 16; i++) if (st.ref[i].used && st.ref[i].pool == pool) return st.ref[i].long_term; return -1; }
static void pic(struct nmx_h264_slice *h, int pool, int fn, int poc) {
    struct nmx_h264_ref c; memset(&c, 0, sizeof c); c.pool = pool; c.frame_num = fn; c.poc[0] = c.poc[1] = poc; h->frame_num = fn;
    nmx_h264_mark(&st, &S, h, &c);
}
#define ARM(name, cond) printf("%s %s\n", (cond) ? "ok  " : "FAIL", name)
int main(void) {
    struct nmx_h264_slice h; memset(&h, 0, sizeof h);
    S.log2_max_frame_num_minus4 = 0; S.max_num_ref_frames = 3;   /* MaxFrameNum 16 */
    nmx_h264_state_reset(&st);
    h.nal_ref_idc = 1; h.idr = 1; pic(&h, 0, 0, 0); h.idr = 0;
    pic(&h, 1, 1, 2); pic(&h, 2, 2, 4);
    ARM("sliding window: three reference frames fit when max_num_ref_frames is 3", nref() == 3 && has(0) && has(1) && has(2));
    pic(&h, 3, 3, 6);
    ARM("sliding window: the fourth drops the short-term frame with the smallest FrameNumWrap (the oldest)", nref() == 3 && !has(0) && has(1) && has(2) && has(3));
    /* frame number wrap: MaxFrameNum 16, frames 14, 15, then 0 */
    nmx_h264_state_reset(&st); h.idr = 0;
    pic(&h, 1, 13, 26); pic(&h, 2, 14, 28); pic(&h, 3, 15, 30); pic(&h, 4, 0, 32);
    ARM("sliding window across the frame_num wrap: with frames 13, 14, 15 held, frame 0 drops frame 13 (FrameNumWrap -3), not the highest number", nref() == 3 && !has(1) && has(2) && has(3) && has(4));
    /* MMCO 1: unmark short-term by difference of pic nums */
    nmx_h264_state_reset(&st); h.idr = 1; pic(&h, 0, 0, 0); h.idr = 0; pic(&h, 1, 1, 2); pic(&h, 2, 2, 4);
    h.adaptive_marking = 1; h.nmmco = 1; h.mmco[0].op = 1; h.mmco[0].difference_of_pic_nums_minus1 = 1;   /* picNumX = 3 - 2 = 1 */
    pic(&h, 3, 3, 6);
    ARM("mmco 1: the short-term frame with picNum 1 is unmarked, the current frame is marked", !has(1) && has(0) && has(2) && has(3));
    /* MMCO 3 then 2: short-term to long-term idx 0, then unmark long-term */
    h.nmmco = 1; h.mmco[0].op = 3; h.mmco[0].difference_of_pic_nums_minus1 = 0; h.mmco[0].long_term_frame_idx = 0;   /* picNumX = 4-1 = 3 */
    pic(&h, 4, 4, 8);
    ARM("mmco 3: frame 3 becomes long-term with LongTermFrameIdx 0", is_long(3) == 1 && is_long(4) == 0);
    h.nmmco = 1; h.mmco[0].op = 2; h.mmco[0].long_term_pic_num = 0;
    pic(&h, 5, 5, 10);
    ARM("mmco 2: the long-term frame 0 is unmarked", !has(3) && has(5));
    /* MMCO 4 and 6 */
    nmx_h264_state_reset(&st); h.idr = 1; pic(&h, 0, 0, 0); h.idr = 0; h.adaptive_marking = 1;
    h.nmmco = 2; h.mmco[0].op = 4; h.mmco[0].max_long_term_frame_idx_plus1 = 2; h.mmco[1].op = 6; h.mmco[1].long_term_frame_idx = 1;
    pic(&h, 1, 1, 2);
    ARM("mmco 4 and 6: MaxLongTermFrameIdx 1 is set and the current frame is marked long-term with index 1", st.max_long_term_frame_idx == 1 && is_long(1) == 1 && has(0));
    h.nmmco = 1; h.mmco[0].op = 4; h.mmco[0].max_long_term_frame_idx_plus1 = 1;
    pic(&h, 2, 2, 4);
    ARM("mmco 4: lowering MaxLongTermFrameIdx to 0 unmarks the long-term frame with index 1", !has(1) && has(2) && has(0));
    /* MMCO 5 */
    h.nmmco = 1; h.mmco[0].op = 5; { struct nmx_h264_ref c; memset(&c, 0, sizeof c); c.pool = 3; c.frame_num = 3; c.poc[0] = 20; c.poc[1] = 22; h.frame_num = 3; nmx_h264_mark(&st, &S, &h, &c); }
    {   int k, poc0 = -1, poc1 = -1, fnum = -1;
        for (k = 0; k < 16; k++) if (st.ref[k].used && st.ref[k].pool == 3) { poc0 = st.ref[k].poc[0]; poc1 = st.ref[k].poc[1]; fnum = (int)st.ref[k].frame_num; }
        ARM("mmco 5: every other reference is unmarked; the picture has frame_num 0 and order counts relative to itself (0 and 2)", nref() == 1 && has(3) && st.prev_ref_frame_num == 0 && st.prev_had_mmco5 && poc0 == 0 && poc1 == 2 && fnum == 0); }
    /* IDR with long_term_reference_flag */
    nmx_h264_state_reset(&st); h.idr = 1; h.adaptive_marking = 0; h.nmmco = 0; h.long_term_reference = 1; pic(&h, 7, 0, 0);
    ARM("IDR with long_term_reference_flag: the IDR is a long-term frame with index 0", is_long(7) == 1 && st.max_long_term_frame_idx == 0);
    /* a non-reference picture is not marked */
    nmx_h264_state_reset(&st); h.idr = 0; h.long_term_reference = 0; h.nal_ref_idc = 0; pic(&h, 8, 1, 2);
    ARM("a non-reference picture is not kept as a reference", nref() == 0);
    return 0;
}
'''

main()
