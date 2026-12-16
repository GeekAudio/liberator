#!/usr/bin/env python3
"""The avcC box of an MP4 (video/nmx_vtsession.h, nmx_vt_from_avcc) on boxes taken from files made by x264: what the VideoToolbox decoder reads to decide whether
it can decode a stream, how NAL units are delimited, and the parameter sets it feeds first. Needs ffmpeg and x264; skipped without.
  usage: test_h264_avcc.py [--old]   (--old: the revision before nmx_vt_from_avcc fails)
"""
import pathlib, re, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
BEFORE = "5376da2"
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


def run(*a, **k):
    return subprocess.run([str(x) for x in a], capture_output=True, text=True, **k)


C = r'''
#include <stdio.h>
#include "nmx_vtsession.h"
int main(int argc, char **argv) {
    static uint8_t buf[8192]; size_t n = fread(buf, 1, sizeof buf, stdin);
    struct nmx_vt_config c; struct nmx_vt_avcc a;
    int rc = nmx_vt_from_avcc(buf, (uint32_t)n, &c, &a);
    printf("rc=%d profile=%u level=%u depth=%u nal_len=%u sps=%u pps=%u size=%ux%u fmt=%08x why=%s\n", rc, c.profile, c.level, c.bit_depth, a.nal_len, a.nsps, a.npps, c.width, c.height, c.pixel_format, c.why ? c.why : "-");
    return 0;
}
'''


def avcc_of(mp4):
    d = mp4.read_bytes()
    i = d.find(b"avcC")
    size = int.from_bytes(d[i - 4:i], "big")
    return d[i + 4:i - 4 + size]


def main():
    if "--old" in sys.argv:
        r = run("git", "-C", ROOT, "show", f"{BEFORE}:video/nmx_vtsession.h")
        check("nmx_vt_from_avcc exists", "nmx_vt_from_avcc" in r.stdout)
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    if not (shutil.which("ffmpeg") and shutil.which("x264")):
        print("SKIP: needs ffmpeg and x264"); sys.exit(0)
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        (t / "a.c").write_text(C)
        r = run("cc", "-O1", "-w", f"-I{ROOT / 'video'}", "-o", t / "a", t / "a.c")
        assert r.returncode == 0, r.stderr

        def parse(name, size, enc, pix=()):
            f = t / (name + ".mp4")
            r = run("ffmpeg", "-nostdin", "-loglevel", "error", "-y", "-f", "lavfi", "-i", f"testsrc2=size={size}:rate=25", "-frames:v", "10", "-c:v", "libx264", *enc, *pix, f)
            assert r.returncode == 0, r.stderr
            return run(t / "a", input=None, stdin=open(self_box(f), "rb")).stdout.strip()

        def self_box(f):
            p = t / (f.stem + ".avcc")
            p.write_bytes(avcc_of(f))
            return p

        o = parse("hi", "1920x1080", ["-profile:v", "high", "-level", "4.0"])
        check("High 8 bit 1080p: profile 100, level 40, 4-byte length prefixes, one sequence and one picture parameter set, coded 1920x1088, '420v'",
              all(x in o for x in ("rc=0", "profile=100", "level=40", "depth=8", "nal_len=4", "sps=1", "pps=1", "size=1920x1088", "fmt=34323076", "why=-")), o)
        o = parse("hi10", "320x240", ["-profile:v", "high10"], ["-pix_fmt", "yuv420p10le"])
        check("High 10: 10 bit, 'x420'", "depth=10" in o and "fmt=78343230" in o, o)
        o = parse("il", "320x240", ["-profile:v", "high", "-flags", "+ildct+ilme", "-x264-params", "mbaff=1:tff=1"])
        check("interlaced (MBAFF): not decoded here, with the reason", "fmt=00000000" in o and "interlaced" in o, o)
        o = parse("base", "320x240", ["-profile:v", "baseline"])
        check("Baseline: profile 66 decodes (8 bit 4:2:0)", "profile=66" in o and "fmt=34323076" in o, o)
        o = parse("y444", "320x240", ["-profile:v", "high444", "-pix_fmt", "yuv444p"])
        check("High 4:4:4: refused (only 4:2:0 is decoded in hardware), with the reason", "fmt=00000000" in o and "4:2:0" in o, o)
        bad_in = run(t / "a", stdin=open(self_box(t / "hi.mp4"), "rb"))
        (t / "short.bin").write_bytes(b"\x01\x64\x00")
        o = run(t / "a", stdin=open(t / "short.bin", "rb")).stdout.strip()
        check("a truncated box is refused (rc -1)", o.startswith("rc=-1"), o)
    if bad:
        print(f"{bad} failing"); sys.exit(1)
    print("all passed")


main()
