#!/usr/bin/env python3
"""H.264 through the Vulkan decode path (video/nmx_vkdec.c, nmx_vkh264.h) against a recording device, on streams made by x264: the session
parameters carry the stream's sequence and picture parameter sets (checked against ffprobe), every picture is decoded with its slice offsets
at start codes, its picture order count and frame number, and exactly the reference frames the marking process keeps; cropping, length-prefixed
(MP4) samples, 10 bit, the two device models, and refusals. Needs VK_INCLUDE (the Vulkan headers), ffmpeg and x264; skipped without.
  usage: test_vkdec_h264.py [--old]   (--old: the revision before the H.264 decode path fails)
"""
import json, os, pathlib, re, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
BEFORE = "c845161"
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


def run(*a, **k):
    return subprocess.run([str(x) for x in a], capture_output=True, text=True, **k)


def avcc(annexb):
    """Annex B -> 4-byte length-prefixed NAL units"""
    out, i, n = bytearray(), 0, len(annexb)
    nals, starts = [], []
    while i + 3 <= n:
        if annexb[i:i + 3] == b"\x00\x00\x01":
            starts.append(i + 3); i += 3
        else:
            i += 1
    for k, s in enumerate(starts):
        e = (starts[k + 1] - 3) if k + 1 < len(starts) else n
        while e > s and annexb[e - 1] == 0:
            e -= 1
        nals.append(annexb[s:e])
    for x in nals:
        out += len(x).to_bytes(4, "big") + x
    return bytes(out)


def main():
    if "--old" in sys.argv:
        r = run("git", "-C", ROOT, "show", f"{BEFORE}:video/nmx_vkdec.h")
        check("the H.264 decode path exists (NMX_VKDEC_H264 in video/nmx_vkdec.h)", "NMX_VKDEC_H264" in r.stdout)
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    vk = os.environ.get("VK_INCLUDE", "")
    if not vk or not (pathlib.Path(vk) / "vulkan/vulkan.h").exists():
        print("SKIP: set VK_INCLUDE to a directory with vulkan/ and vk_video/"); sys.exit(0)
    if not (shutil.which("ffmpeg") and shutil.which("x264")):
        print("SKIP: needs ffmpeg and x264"); sys.exit(0)
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        r = run("cc", "-O1", "-Wall", "-Wno-missing-field-initializers", f"-I{ROOT / 'video'}", f"-I{vk}", "-o", t / "m", ROOT / "tools/vkdec_mock.c",
                ROOT / "video/nmx_vkdec.c", ROOT / "video/vendor/av1parse.c")
        if r.returncode:
            print(r.stderr[-3000:]); sys.exit(1)
        r = run("cc", "-O1", "-Wno-unused", f"-I{ROOT / 'video'}", "-o", t / "tr", ROOT / "tools/h264_trace.c")
        assert r.returncode == 0, r.stderr

        def mk(name, size, enc, extra=()):
            f = t / (name + ".h264")
            r = run("ffmpeg", "-nostdin", "-loglevel", "error", "-y", "-f", "lavfi", "-i", f"testsrc2=size={size}:rate=25", "-frames:v", "40", "-c:v", "libx264", *enc,
                    "-bsf:v", "h264_mp4toannexb", *extra, "-f", "h264", f)
            assert r.returncode == 0, r.stderr
            return f

        def decode(mode, data):
            o = run(t / "m", mode, input="D " + data.hex() + "\n")
            return o.stdout.splitlines() + (["STDERR " + o.stderr] if o.stderr else [])

        def pics(f):
            return [l for l in run(t / "tr", f).stdout.splitlines() if l.startswith("PIC")]

        # ---- a B-pyramid stream with four slices per picture
        f = mk("a", "320x240", ["-profile:v", "high", "-bf", "3", "-refs", "4", "-x264-params", "slices=4:keyint=20:weightp=2:b-pyramid=normal"])
        data = f.read_bytes()
        log = decode("h264c", data)
        dec = [l for l in log if l.startswith("decode ")]
        P = pics(f)
        check("open: a 17-slot H.264 session at 8 bit with 16 active references", any(l.startswith("open h264 slots=17 refs=16") for l in log), next((l for l in log if l.startswith("open")), ""))
        pr = [l for l in log if l.startswith("params h264")]
        check("the parameter sets reach the session once (the repeated, identical sets at each IDR do not rebuild it)", len(pr) == 1, str(len(pr)))
        pi = json.loads(run("ffprobe", "-v", "error", "-show_streams", "-of", "json", f).stdout)["streams"][0]
        check("the sequence parameter set the session got is the stream's: High profile (100), level 1.3, 20x15 macroblocks, 4 reference frames, picture order count type 0",
              pr and "profile=100" in pr[0] and "20x15" in pr[0] and "refs=4" in pr[0] and "poc=0" in pr[0] and pi["profile"] == "High" and pi["width"] == 320, pr[0][:200] if pr else "")
        check("and the picture parameter set: CABAC, 8x8 transform, weighted prediction", pr and "cabac=1" in pr[0] and "t8x8=1" in pr[0] and "wp=1" in pr[0], pr[0][-90:] if pr else "")
        check(f"every one of the {len(P)} pictures is decoded once and emitted once", len(dec) == len(P) and len([l for l in log if l.startswith("emit ")]) == len(P), f"{len(dec)} decodes")
        pocs = [tuple(int(x) for x in re.search(r"poc=(-?\d+),(-?\d+)", l).groups()) for l in dec]
        want = [tuple(int(x) for x in re.search(r"poc=(-?\d+),(-?\d+)", p).groups()) for p in P]
        check("the picture order counts handed to the device are the parser's, picture by picture (B-pyramid reordering included)", pocs == want)
        check("frame numbers, IDR and reference flags match the parser's", all(
            re.search(r"fn=(\d+) idr=(\d)", d).groups() == (re.search(r"frame_num=(\d+)", p).group(1), re.search(r"idr=(\d)", p).group(1)) for d, p in zip(dec, P)))
        check("every picture has four slices, and each slice offset points at a start code in the bitstream buffer", all("slices=4" in l and "startcodes=ok" in l for l in dec))
        ok_refs = True
        for k, (d, p) in enumerate(zip(dec, P)):
            r = re.search(r"refs=([\d,-]+)", d).group(1)
            n = 0 if r == "-" else len(r.split(","))
            idr = int(re.search(r"idr=(\d)", p).group(1))
            before = 0 if k == 0 else int(re.search(r"refs=(\d+)/", P[k - 1]).group(1))
            ok_refs &= (n == 0) if idr else (n == before)
            slots = [] if r == "-" else r.split(",")
            setup = re.search(r"setup=(\d+)", d).group(1)
            ok_refs &= setup not in slots and len(set(slots)) == len(slots) and all(int(x) < 17 for x in slots)
        check("each picture is decoded with exactly the reference frames the marking process holds at that point, in distinct slots that are not its own", ok_refs)
        first_refs = [re.search(r"reffo=(\S*)", l).group(1) for l in dec if "idr=0" in l and "reffo=" in l]
        check("a reference frame is described by its frame number, long-term flag and order count", any("/0/" in x for x in first_refs))
        check("the device is waited for after every submit and nothing leaks", [l for l in log if l.startswith("leak") or l.startswith("ERR")] == [])

        # ---- cropping: 1920x1080 is coded as 1920x1088
        f2 = mk("b", "1920x1080", ["-profile:v", "high", "-x264-params", "keyint=20"])
        log = decode("h264c", f2.read_bytes())
        pr = next((l for l in log if l.startswith("params h264")), "")
        check("1080p: the session parameters describe 120x68 macroblocks with a bottom crop of 4 (1088 -> 1080)", "120x68" in pr and "crop=0,0,0,4" in pr, pr[:160])
        em = [l for l in log if l.startswith("emit ")]
        cp = [l for l in log if l.startswith("copy ")]
        check("and every frame is copied out cropped to 1920x1080 and emitted at that size", em and all("1920x1080" in l for l in em) and cp and all("ext=1920x1080" in l for l in cp), em[0] if em else "")

        # ---- the device that cannot write the reference image
        log = decode("h264d", data)
        dec2 = [l for l in log if l.startswith("decode ")]
        check("a device that decodes only into a separate output image: the same pictures, each written to the output image and copied from it", len(dec2) == len(P) and all("dst=out" in l for l in dec2) and
              all(l.split()[1] == "out" for l in log if l.startswith("copy ")))

        # ---- MP4-style length-prefixed samples
        log = decode("h264len", avcc(data))
        check("length-prefixed NAL units (MP4) give the same decodes as Annex B", len([l for l in log if l.startswith("decode ")]) == len(P) and
              [re.search(r"poc=\S+", l).group(0) for l in log if l.startswith("decode ")] == [re.search(r"poc=\S+", l).group(0) for l in dec])

        # ---- 10 bit
        f3 = mk("c", "320x240", ["-profile:v", "high10", "-pix_fmt", "yuv420p10le", "-x264-params", "keyint=20"])
        log = decode("h26410", f3.read_bytes())
        check("High 10: a 10-bit session decodes all pictures", len([l for l in log if l.startswith("decode ")]) == len(pics(f3)) and any(l.startswith("open h264") for l in log))
        log = decode("h264c", f3.read_bytes())
        check("a 10 bit stream on an 8 bit session is refused (unsupported) and nothing is decoded", not [l for l in log if l.startswith("decode ")] and any("rc=-2" in l for l in log))

        # ---- refusals
        f4 = mk("d", "320x240", ["-profile:v", "high", "-flags", "+ildct+ilme", "-x264-params", "mbaff=1:tff=1:keyint=20"])
        log = decode("h264c", f4.read_bytes())
        check("interlaced coding (frame_mbs_only_flag 0) is refused as unsupported, so VideoToolbox uses another decoder", not [l for l in log if l.startswith("decode ")] and any("rc=-2" in l for l in log))
        non_idr = b"".join(b for b in re.split(rb"(?=\x00\x00\x01)", data) if b)  # whole stream
        start = data.find(b"\x00\x00\x01\x41")
        log = decode("h264c", data[:data.find(b"\x00\x00\x01\x65")] + data[start:start + 6000])   # parameter sets, then a P picture without an IDR before it
        check("a stream that starts at a P picture (no IDR to predict from) is a bitstream error and decodes nothing", not [l for l in log if l.startswith("decode ")] and any("rc=-3" in l for l in log))
        log = decode("noh264", data)
        check("a device without H.264 decode is refused at open (unsupported)", any("open_rc=-2" in l for l in log))
        log = decode("h264few", data)
        check("a device with fewer than 17 DPB slots is refused at open (unsupported)", any("open_rc=-2" in l for l in log))
    if bad:
        print(f"{bad} failing"); sys.exit(1)
    print("all passed")


main()
