#!/usr/bin/env python3
"""H.265 through the Vulkan decode path (video/nmx_vkdec.c, nmx_vkh265.h) against a recording device, on streams made by x265: the session
parameters carry the stream's VPS, SPS and PPS, every picture is decoded with its slice segment offsets at start codes, its picture order
count and exactly the reference picture set the parser derives (the three lists, as pool slots); leading pictures that cannot be decoded
are skipped, cropping, length-prefixed (MP4) samples, 10 bit, the two device models, and refusals. Needs VK_INCLUDE (the Vulkan headers),
ffmpeg and x265; skipped without.
  usage: test_vkdec_hevc.py [--old]   (--old: the revision before the H.265 decode path fails)
"""
import os, pathlib, re, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
BEFORE = "59ebdfd"
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


def run(*a, **k):
    return subprocess.run([str(x) for x in a], capture_output=True, text=True, **k)


def nal_units(annexb):
    starts, i, n = [], 0, len(annexb)
    while i + 3 <= n:
        if annexb[i:i + 3] == b"\x00\x00\x01":
            starts.append(i + 3); i += 3
        else:
            i += 1
    out = []
    for k, s in enumerate(starts):
        e = (starts[k + 1] - 3) if k + 1 < len(starts) else n
        while e > s and annexb[e - 1] == 0:
            e -= 1
        out.append(annexb[s:e])
    return out


def hvcc(annexb):
    """Annex B -> 4-byte length-prefixed NAL units"""
    return b"".join(len(x).to_bytes(4, "big") + x for x in nal_units(annexb))


def nal_type(x):
    return (x[0] >> 1) & 63


def main():
    if "--old" in sys.argv:
        r = run("git", "-C", ROOT, "show", f"{BEFORE}:video/nmx_vkdec.h")
        check("the H.265 decode path exists (NMX_VKDEC_H265 in video/nmx_vkdec.h)", "NMX_VKDEC_H265" in r.stdout)
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    vk = os.environ.get("VK_INCLUDE", "")
    if not vk or not (pathlib.Path(vk) / "vulkan/vulkan.h").exists():
        print("SKIP: set VK_INCLUDE to a directory with vulkan/ and vk_video/"); sys.exit(0)
    if not (shutil.which("ffmpeg") and shutil.which("x265")):
        print("SKIP: needs ffmpeg and x265"); sys.exit(0)
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        r = run("cc", "-O1", "-Wall", "-Wno-missing-field-initializers", f"-I{ROOT / 'video'}", f"-I{vk}", "-o", t / "m", ROOT / "tools/vkdec_mock.c",
                ROOT / "video/nmx_vkdec.c", ROOT / "video/vendor/av1parse.c")
        if r.returncode:
            print(r.stderr[-3000:]); sys.exit(1)
        r = run("cc", "-O1", "-Wno-unused", f"-I{ROOT / 'video'}", "-o", t / "tr", ROOT / "tools/hevc_trace.c")
        assert r.returncode == 0, r.stderr

        def mk(name, size, params, pix="yuv420p", frames=40):
            f = t / (name + ".h265")
            r = run("ffmpeg", "-nostdin", "-loglevel", "error", "-y", "-f", "lavfi", "-i", f"testsrc2=size={size}:rate=25", "-frames:v", str(frames), "-pix_fmt", pix,
                    "-c:v", "libx265", "-x265-params", "log-level=none:" + params, "-f", "hevc", f)
            assert r.returncode == 0, r.stderr
            return f

        def decode(mode, data):
            o = run(t / "m", mode, input="D " + data.hex() + "\n")
            return o.stdout.splitlines() + (["STDERR " + o.stderr] if o.stderr else [])

        def pics(data, name="p"):
            f = t / (name + ".bin"); f.write_bytes(data)
            return [l for l in run(t / "tr", f).stdout.splitlines() if l.startswith("PIC") and "skipped" not in l]

        def lists(l):
            s = re.search(r"sets=(\S+)", l).group(1).split("/")
            return [0 if x == "-" else len(x.split(",")) for x in s]

        # ---- a B-pyramid stream with four slices per picture
        f = mk("a", "320x240", "bframes=4:b-pyramid=1:ref=4:keyint=20:slices=4:weightp=1:no-open-gop=1")
        data = f.read_bytes()
        log = decode("h265c", data)
        dec = [l for l in log if l.startswith("decode ")]
        P = pics(data)
        check("open: a 17-slot H.265 session at 8 bit with 16 active references", any(l.startswith("open h265 slots=17 refs=16") for l in log), next((l for l in log if l.startswith("open")), ""))
        pr = [l for l in log if l.startswith("params h265")]
        check("the parameter sets reach the session once (the repeated, identical sets at each IDR do not rebuild it)", len(pr) == 1 and "vps=1 sps=1 pps=1" in pr[0], str(len(pr)))
        check("the sequence parameter set the session got is the stream's: Main profile (1), 320x240, no conformance window, 8 bit", pr and "profile=1 " in pr[0] and " 320x240 " in pr[0] and "conf=0,0,0,0" in pr[0] and "depth=8" in pr[0], pr[0][:200] if pr else "")
        check(f"every one of the {len(P)} pictures is decoded once and emitted once", len(dec) == len(P) and len([l for l in log if l.startswith("emit ")]) == len(P), f"{len(dec)} decodes")
        pocs = [int(re.search(r" poc=(-?\d+)", l).group(1)) for l in dec]
        want = [int(re.search(r" poc=(-?\d+)", p).group(1)) for p in P]
        check("the picture order counts handed to the device are the parser's, picture by picture (B-pyramid reordering included)", pocs == want)
        check("IRAP and IDR flags match the parser's", all(("idr=1" in d) == ("idr=1" in p) for d, p in zip(dec, P)))
        check("every picture has four slice segments, and each offset points at a start code in the bitstream buffer", all("slices=4" in l and "startcodes=ok" in l for l in dec))
        ok = True
        for d, p in zip(dec, P):
            m = re.search(r"before=(\d+) after=(\d+) lt=(\d+) dpb=(\d+)/", p)
            b, a, lt, used = (int(x) for x in m.groups())
            nrefs = 0 if re.search(r"refs=(\S+)", d).group(1) == "-" else len(re.search(r"refs=(\S+)", d).group(1).split(","))
            idr = "idr=1" in d
            ok &= lists(d) == [b, a, lt] and (nrefs == 0 if idr else nrefs == used)
            slots = [] if re.search(r"refs=(\S+)", d).group(1) == "-" else re.search(r"refs=(\S+)", d).group(1).split(",")
            setup = re.search(r"setup=(\d+)", d).group(1)
            ok &= setup not in slots and len(set(slots)) == len(slots) and all(int(x) < 17 for x in slots)
        check("each picture is decoded with the three lists of its reference picture set (StCurrBefore, StCurrAfter, LtCurr) as the parser derives them, and the reference slots "
              "the set keeps, distinct and not its own", ok)
        check("a reference slot is described by its picture order count and long-term flag", any(re.search(r"reffo=\d+:-?\d+/0", l) for l in dec))
        check("every list entry names a slot that is among the reference slots of that decode", all(
            set(x for g in re.search(r"sets=(\S+)", l).group(1).replace("/", ",").split(",") if g != "-" for x in [g]) <=
            set(([] if re.search(r"refs=(\S+)", l).group(1) == "-" else re.search(r"refs=(\S+)", l).group(1).split(","))) for l in dec))
        check("nothing leaks and no error is logged", [l for l in log if l.startswith("leak") or l.startswith("ERR")] == [])

        # ---- cropping: 1914x1078 is coded as 1920x1080 with a conformance window (right 3, bottom 1, in chroma samples)
        f2 = mk("b", "1914x1078", "keyint=20", frames=12)
        log = decode("h265c", f2.read_bytes())
        pr = next((l for l in log if l.startswith("params h265")), "")
        check("1914x1078: the session parameters describe 1920x1080 with a conformance window of 3 on the right and 1 at the bottom", " 1920x1080 " in pr and "conf=0,3,0,1" in pr, pr[:200])
        em = [l for l in log if l.startswith("emit ")]
        cp = [l for l in log if l.startswith("copy ")]
        check("and every frame is copied out cropped to 1914x1078 and emitted at that size", em and all("1914x1078" in l for l in em) and cp and all("ext=1914x1078" in l for l in cp), em[0] if em else "")
        f2 = mk("b2", "1920x1080", "keyint=20", frames=6)
        log = decode("h265c", f2.read_bytes())
        pr = next((l for l in log if l.startswith("params h265")), "")
        check("1080p needs no window (1080 is a multiple of the 8-sample coding block): coded and emitted at 1920x1080", " 1920x1080 " in pr and "conf=0,0,0,0" in pr and
              all("1920x1080" in l for l in log if l.startswith("emit ")))

        # ---- the device that cannot write the reference image
        log = decode("h265d", data)
        dec2 = [l for l in log if l.startswith("decode ")]
        check("a device that decodes only into a separate output image: the same pictures, each written to the output image and copied from it", len(dec2) == len(P) and all("dst=out" in l for l in dec2) and
              all(l.split()[1] == "out" for l in log if l.startswith("copy ")))

        # ---- MP4-style length-prefixed samples
        log = decode("h265len", hvcc(data))
        check("length-prefixed NAL units (MP4) give the same decodes as Annex B", [re.search(r" poc=\S+", l).group(0) for l in log if l.startswith("decode ")] == [re.search(r" poc=\S+", l).group(0) for l in dec])

        # ---- what libnmxvt does: the parameter sets of the hvcC box first, then one sample (access unit) per call, slices only, length-prefixed
        nl = nal_units(data)
        au, cur = [], []
        for x in nl:
            if nal_type(x) in (32, 33, 34, 35, 39, 40):
                continue
            if nal_type(x) <= 21 and (x[2] & 0x80) and cur:
                au.append(cur); cur = []
            cur.append(x)
        au.append(cur)
        lines = ["D " + b"".join(len(x).to_bytes(4, "big") + x for x in nl[:3]).hex()] + ["D " + b"".join(len(x).to_bytes(4, "big") + x for x in s).hex() for s in au]
        o = run(t / "m", "h265len", input="\n".join(lines) + "\n")
        log = o.stdout.splitlines()
        check("parameter sets first, then one access unit per call (as VideoToolbox hands them over): every picture is decoded once, every call returns 0, the session is built once",
              len([l for l in log if l.startswith("decode ")]) == len(P) and [l for l in log if l.startswith("rc=")] == ["rc=0"] * (len(au) + 1) and len([l for l in log if l.startswith("params h265")]) == 1,
              f"{len(au)} access units")

        # ---- random access: a stream that starts at a CRA picture, with leading pictures that need pictures before it
        g = mk("c", "320x240", "bframes=3:open-gop=1:keyint=15:min-keyint=15", frames=60)
        gdata = g.read_bytes()
        nals = nal_units(gdata)
        cras = [i for i, x in enumerate(nals) if nal_type(x) == 21]
        ras = [i for i, x in enumerate(nals) if nal_type(x) in (8, 9)]
        check("the open-GOP stream has CRA pictures with RASL pictures after them", len(cras) >= 2 and ras, f"{len(cras)} CRA, {len(ras)} RASL")
        k = cras[1]
        ps = [x for x in nals if nal_type(x) in (32, 33, 34)]
        cut = b"".join(b"\x00\x00\x01" + x for x in ps[:3] + nals[k:])
        log = decode("h265c", cut)
        dec3 = [l for l in log if l.startswith("decode ")]
        P3 = pics(cut, "cut")
        allp = run(t / "tr", t / "cut.bin").stdout.splitlines()
        skipped = [l for l in allp if "skipped" in l]
        check("a stream cut to start at a CRA picture: its RASL pictures are skipped, as 8.1.3 says (they refer to pictures that are not there)", skipped and len(dec3) == len(P3) and
              [int(re.search(r" poc=(-?\d+)", l).group(1)) for l in dec3] == [int(re.search(r" poc=(-?\d+)", p).group(1)) for p in P3] and any("rc=0" in l for l in log), f"{len(skipped)} skipped")

        # ---- 10 bit
        h = mk("d", "320x240", "keyint=20:output-depth=10", pix="yuv420p10le", frames=20)
        log = decode("h26510", h.read_bytes())
        check("Main 10: a 10-bit session decodes all pictures", len([l for l in log if l.startswith("decode ")]) == len(pics(h.read_bytes())) and any(l.startswith("open h265") for l in log) and
              any("profile=2 " in l and "depth=10" in l for l in log if l.startswith("params")))
        log = decode("h265c", h.read_bytes())
        check("a 10 bit stream on an 8 bit session is refused (unsupported) and nothing is decoded", not [l for l in log if l.startswith("decode ")] and any("rc=-2" in l for l in log))

        # ---- refusals
        h4 = mk("e", "320x240", "keyint=20", pix="yuv444p", frames=6)
        log = decode("h265c", h4.read_bytes())
        check("4:4:4 (a range extensions profile) is refused as unsupported, so VideoToolbox uses another decoder", not [l for l in log if l.startswith("decode ")] and any("rc=-2" in l for l in log))
        k2 = next(i for i, x in enumerate(nals) if nal_type(x) in (0, 1))
        log = decode("h265c", b"".join(b"\x00\x00\x01" + x for x in ps[:3] + nals[k2:k2 + 1]))
        check("a stream that starts at a trailing picture (no random access point to predict from) is a bitstream error and decodes nothing", not [l for l in log if l.startswith("decode ")] and any("rc=-3" in l for l in log))
        lowdelay = mk("f", "320x240", "bframes=0:keyint=40:ref=1", frames=12)
        ln = nal_units(lowdelay.read_bytes())
        slices = [i for i, x in enumerate(ln) if nal_type(x) in (0, 1)]
        drop = slices[1]
        log = decode("h265c", b"".join(b"\x00\x00\x01" + x for i, x in enumerate(ln) if i != drop))
        check("a P picture removed from the stream: the next picture needs a reference that is not there, which is a bitstream error (no concealment)", any("rc=-3" in l for l in log) and
              len([l for l in log if l.startswith("decode ")]) < 11)
        log = decode("noh265", data)
        check("a device without H.265 decode is refused at open (unsupported)", any("open_rc=-2" in l for l in log))
    if bad:
        print(f"{bad} failing"); sys.exit(1)
    print("all passed")


main()
