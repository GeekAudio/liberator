#!/usr/bin/env python3
"""The hvcC box of an MP4 (video/nmx_vtsession.h, nmx_vt_from_hvcc) on boxes taken from files made by x265: what the VideoToolbox decoder reads to decide whether
it can decode a stream, how NAL units are delimited, and the parameter sets it feeds first. Needs ffmpeg and x265; skipped without.
  usage: test_hevc_hvcc.py [--old]   (--old: the revision before nmx_vt_from_hvcc fails)
"""
import pathlib, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
BEFORE = "93eb5be"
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
    struct nmx_vt_config c; struct nmx_vt_hvcc a;
    int rc = nmx_vt_from_hvcc(buf, (uint32_t)n, &c, &a);
    printf("rc=%d profile=%u level=%u depth=%u nal_len=%u vps=%u sps=%u pps=%u order=", rc, c.profile, c.level, c.bit_depth, a.nal_len, a.nvps, a.nsps, a.npps);
    for (unsigned i = 0; i < a.n; i++) printf("%u,", (a.nal[i][0] >> 1) & 63);
    printf(" size=%ux%u fmt=%08x why=%s\n", c.width, c.height, c.pixel_format, c.why ? c.why : "-");
    return 0;
}
'''


def hvcc_of(mp4):
    d = mp4.read_bytes()
    i = d.find(b"hvcC")
    size = int.from_bytes(d[i - 4:i], "big")
    return d[i + 4:i - 4 + size]


def main():
    if "--old" in sys.argv:
        r = run("git", "-C", ROOT, "show", f"{BEFORE}:video/nmx_vtsession.h")
        check("nmx_vt_from_hvcc exists", "nmx_vt_from_hvcc" in r.stdout)
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    if not (shutil.which("ffmpeg") and shutil.which("x265")):
        print("SKIP: needs ffmpeg and x265"); sys.exit(0)
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        (t / "a.c").write_text(C)
        r = run("cc", "-O1", "-w", f"-I{ROOT / 'video'}", "-o", t / "a", t / "a.c")
        assert r.returncode == 0, r.stderr

        def parse(name, size, params, pix="yuv420p"):
            f = t / (name + ".mp4")
            r = run("ffmpeg", "-nostdin", "-loglevel", "error", "-y", "-f", "lavfi", "-i", f"testsrc2=size={size}:rate=25", "-frames:v", "10", "-pix_fmt", pix, "-c:v", "libx265",
                    "-tag:v", "hvc1", "-x265-params", "log-level=none:" + params, f)
            assert r.returncode == 0, r.stderr
            p = t / (name + ".hvcc")
            p.write_bytes(hvcc_of(f))
            return run(t / "a", stdin=open(p, "rb")).stdout.strip()

        o = parse("hi", "1920x1080", "keyint=20")
        check("Main 8 bit 1080p: profile 1, level 120 (4.0 is 120, 5.0 is 150: whatever the encoder wrote), 4-byte length prefixes, one video, one sequence and one picture "
              "parameter set in the order VPS, SPS, PPS, coded 1920x1080, '420v'",
              all(x in o for x in ("rc=0", "profile=1 ", "depth=8", "nal_len=4", "vps=1", "sps=1", "pps=1", "order=32,33,34,", "size=1920x1080", "fmt=34323076", "why=-")), o)
        o = parse("odd", "1914x1078", "keyint=20")
        check("1914x1078: the size is the coded size of the sequence parameter set (1920x1080), the picture is cropped later", "size=1920x1080" in o, o)
        o = parse("m10", "320x240", "keyint=20:output-depth=10", "yuv420p10le")
        check("Main 10: profile 2, 10 bit, 'x420'", all(x in o for x in ("profile=2 ", "depth=10", "fmt=78343230")), o)
        o = parse("y444", "320x240", "keyint=20", "yuv444p")
        check("4:4:4: refused (only 4:2:0 is decoded in hardware), with the reason", "fmt=00000000" in o and "4:2:0" in o, o)
        o = parse("m12", "320x240", "keyint=20:output-depth=12", "yuv420p12le")
        check("12 bit 4:2:0 (Main 12): refused with the reason", "fmt=00000000" in o and ("12" in o or "Main" in o or "bit" in o), o)
        (t / "short.bin").write_bytes(b"\x01\x01\x60\x00\x00")
        o = run(t / "a", stdin=open(t / "short.bin", "rb")).stdout.strip()
        check("a truncated box is refused (rc -1)", o.startswith("rc=-1"), o)
        d = bytearray((t / "hi.hvcc").read_bytes()); d[0] = 2
        (t / "ver.bin").write_bytes(bytes(d))
        o = run(t / "a", stdin=open(t / "ver.bin", "rb")).stdout.strip()
        check("an unknown configuration version is refused (rc -1)", o.startswith("rc=-1"), o)
        d = (t / "hi.hvcc").read_bytes()
        (t / "cut.bin").write_bytes(d[:40])
        o = run(t / "a", stdin=open(t / "cut.bin", "rb")).stdout.strip()
        check("a box cut inside a parameter set is refused (rc -1)", o.startswith("rc=-1"), o)
    if bad:
        print(f"{bad} failing"); sys.exit(1)
    print("all passed")


main()
