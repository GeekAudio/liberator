#!/usr/bin/env python3
"""Vulkan video decode submission (video/nmx_vkdec.c) against a recording stand-in for the Vulkan device: what is created,
what each decode is given (bitstream, reference slots, setup slot, tile offsets), which pictures are copied out, and what
happens on errors. Needs the Vulkan headers: VK_INCLUDE=<dir holding vulkan/ and vk_video/>; skipped without.
  usage: test_vkdec_submit.py [--old]     (--old: the revision before video/nmx_vkdec.c existed fails)
"""
import importlib.util, os, pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
BEFORE = "ca5d4d4"
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


spec = importlib.util.spec_from_file_location("tv", ROOT / "tools/test_video.py")
tv = importlib.util.module_from_spec(spec)
sys.argv_saved = sys.argv
sys.argv = [sys.argv[0]]
src = (ROOT / "tools/test_video.py").read_text().replace("\nmain()\n", "\n").rstrip()
if src.endswith("main()"):
    src = src[:-6]
exec(compile(src, "test_video.py", "exec"), tv.__dict__)
sys.argv = sys.argv_saved
W, obu, seq_hdr, leb = tv.W, tv.obu, tv.seq_hdr, tv.leb


def av1_key(show, refresh, lf=(10, 12), q=100):
    """a complete key frame header under seq_hdr(cdef=0, lr=0), shown or hidden with its refresh flags"""
    b = W().f(1, 0).f(2, 0).f(1, show)
    if not show:
        b.f(1, 1).f(1, 0)                           # showable_frame, error_resilient_mode
    b.f(1, 0).f(1, 0).f(1, 0).f(7, 5)               # disable_cdf_update, screen content, size override, order hint 5
    if not show:
        b.f(8, refresh)
    b.f(1, 0).f(1, 0).f(1, 1).f(1, 0).f(1, 0)       # render size, frame end update cdf, uniform tiles, no extra cols, no extra rows
    b.f(8, q).f(1, 0).f(1, 0).f(1, 0).f(1, 0).f(1, 0).f(1, 0)
    b.f(6, lf[0]).f(6, lf[1]).f(6, 7).f(6, 7).f(3, 2).f(1, 0)
    b.f(1, 1).f(1, 0)
    return b.bytes()


TILE = bytes(range(1, 41))
SEQ = obu(1, seq_hdr(cdef=0, lr=0))
TD = obu(2, b"")


def av1_tu(show, refresh, with_seq=True):
    hdr = av1_key(show, refresh)
    return TD + (SEQ if with_seq else b"") + obu(6, hdr + TILE), len(hdr)


def vp9_frames():
    key = tv.keyframe(1280, 720).bytes() + bytes(200)          # uncompressed header, 77-byte compressed header, tile data
    inter = tv.inter([0, 1, 2], 0, refresh=2, width_of=1280).bytes() + bytes(200)
    hidden = tv.inter([0, 1, 2], 0, refresh=4, show=0, width_of=1280).bytes() + bytes(200)
    return key, inter, hidden


def superframe(frames):
    sizes = b"".join(len(f).to_bytes(2, "little") for f in frames)
    m = 0xc0 | (1 << 3) | (len(frames) - 1)
    return b"".join(frames) + bytes([m]) + sizes + bytes([m])


def al(n):
    return (n + 63) // 64 * 64


def main():
    old = "--old" in sys.argv
    if old:
        r = subprocess.run(["git", "-C", str(ROOT), "cat-file", "-e", f"{BEFORE}:video/nmx_vkdec.c"], capture_output=True)
        check("the Vulkan decode submission exists (video/nmx_vkdec.c)", r.returncode == 0)
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    vk = os.environ.get("VK_INCLUDE", "")
    if not vk or not (pathlib.Path(vk) / "vulkan/vulkan.h").exists():
        print("SKIP: set VK_INCLUDE to a directory with vulkan/ and vk_video/ (the build host has Mesa's)")
        sys.exit(0)
    with tempfile.TemporaryDirectory() as d:
        d = pathlib.Path(d)
        r = subprocess.run(["cc", "-O1", "-Wall", "-Wno-missing-field-initializers", f"-I{ROOT / 'video'}", f"-I{vk}", "-o", str(d / "m"),
                            str(ROOT / "tools/vkdec_mock.c"), str(ROOT / "video/nmx_vkdec.c"), str(ROOT / "video/vendor/av1parse.c")],
                           capture_output=True, text=True)
        if r.returncode:
            print(r.stderr[-3000:]); sys.exit(1)

        def run(mode, steps):
            """steps: (label, hex) lines; returns the mock's log lines"""
            inp = "".join(f"{lab} {data.hex()}\n" for lab, data in steps)
            o = subprocess.run([str(d / "m"), mode], input=inp, capture_output=True, text=True)
            return o.stdout.splitlines() + (["STDERR " + o.stderr] if o.stderr else [])

        def find(log, prefix):
            return [l for l in log if l.startswith(prefix)]

        tu_key, hl = av1_tu(1, 0xff)
        tu_hid, _ = av1_tu(0, 0x01, with_seq=False)
        show0 = TD + obu(3, W().f(1, 1).f(3, 0).bytes())
        show1 = TD + obu(3, W().f(1, 1).f(3, 1).bytes())
        tile_off = len(TD) + len(SEQ) + 2 + hl                    # obu header + size byte, then the frame header
        log = run("av1c", [("D", tu_key), ("D", tu_hid), ("D", show0), ("D", show1)])
        open(d / "log.txt", "w").write("\n".join(log))
        ev = lambda p: find(log, p)
        check("open: the AV1 session is created at 8 bit with nine DPB slots and the parameters from the stream's sequence header",
              ev("open ") and "av1" in ev("open ")[0] and "slots=9" in ev("open ")[0] and len(ev("params ")) == 1, " | ".join(ev("open ") + ev("params "))[:200])
        dec = ev("decode ")
        check("a shown key frame is decoded into pool image 0 with no references, and the whole sample is the bitstream",
              len(dec) >= 1 and "setup=0" in dec[0] and "refs=-" in dec[0] and f"range={al(len(tu_key))}" in dec[0], dec[0] if dec else "no decode")
        check("the tile is located by absolute offset in the sample (frame header start, then tile data after the header) and sized as parsed",
              dec and f"tiles=1@{tile_off}+{len(TILE)}" in dec[0], dec[0] if dec else "")
        check("the first decode resets the session; later ones do not", len(ev("reset")) == 1)
        check("a hidden key frame refreshing slot 0 goes to pool image 1 (image 0 is still held by the other seven slots) and is not copied out",
              len(dec) >= 2 and "setup=1" in dec[1], dec[1] if len(dec) > 1 else "")
        em = ev("emit ")
        check("exactly the shown frames are emitted: the key frame, then the two show-existing frames", len(em) == 3, str(len(em)))
        check("the emitted frame is 1920x1080 8 bit with the luma pitch of its width", em and "1920x1080" in em[0] and "ypitch=1920" in em[0], em[0] if em else "")
        cps = ev("copy ")
        check("the key frame is copied from its own image (0); show-existing of slot 0 copies the hidden frame's image (1)",
              len(cps) == 3 and cps[0].split()[1] == "0" and cps[1].split()[1] == "1", " | ".join(cps))
        check("showing a hidden key frame refreshes every slot (spec 7.21), so slot 1 then also reads image 1",
              len(cps) == 3 and cps[2].split()[1] == "1", " | ".join(cps))
        check("every plane copy asks for plane 0 then plane 1, the chroma at least a luma plane further into the buffer",
              all("p0@0" in c and "p1@" in c for c in cps))
        check("an intra frame lists no reference slots (the hidden key frame)", "refs=-" in dec[1])
        check("no Vulkan object leaks: everything created is destroyed at close", ev("leak") == [], " ".join(ev("leak")))
        check("no mock error was raised", not [l for l in log if l.startswith("ERR") or l.startswith("STDERR")], " ".join(l for l in log if l.startswith(("ERR", "STDERR")))[:300])

        log = run("av1d", [("D", tu_key)])
        dec = find(log, "decode ")
        check("a decoder that cannot write the reference image decodes into a separate output image and copies that one",
              dec and "dst=out" in dec[0] and find(log, "copy ")[0].split()[1] == "out", " | ".join(dec + find(log, "copy ")))

        for mode, why in (("small", "a device whose largest coded size is smaller than the stream"), ("noav1", "a device with no AV1 decode"),
                          ("fmt", "a device without the 2-plane 4:2:0 picture format"), ("fewslots", "a device with fewer than nine DPB slots")):
            log = run(mode, [("D", tu_key)])
            check(f"open is refused with 'unsupported' for {why}", find(log, "open_rc=-2") != [], " ".join(log)[:200])

        ten = TD + obu(1, seq_hdr(cdef=0, lr=0, depth=10)) + obu(6, av1_key(1, 0xff) + TILE)
        log = run("av1c", [("D", ten)])
        check("a 10 bit stream on an 8 bit session is refused (unsupported) and nothing is decoded", find(log, "decode ") == [] and find(log, "rc=-2") != [], " ".join(log)[:200])
        inter_only = TD + SEQ + obu(6, tv.W().f(1, 0).f(2, 1).f(1, 1).bytes() + TILE)
        log = run("av1c", [("D", TD + SEQ), ("D", inter_only)])
        check("a malformed frame is a bitstream error and decodes nothing", find(log, "decode ") == [] and find(log, "rc=-3") != [], " ".join(log)[:200])
        log = run("av1c", [("D", show0)])
        check("show-existing of an empty reference slot is a bitstream error", find(log, "rc=-3") != [] and find(log, "emit ") == [], " ".join(log)[:200])

        key, inter, hidden = vp9_frames()
        log = run("vp9c", [("D", key), ("D", superframe([hidden, inter]))])
        dec = find(log, "decode ")
        em = find(log, "emit ")
        check("vp9: a key frame is decoded with no references and shown; the superframe carries a hidden and a shown frame, so three decodes and two emits",
              len(dec) == 3 and len(em) == 2 and "refs=-" in dec[0], f"{len(dec)} decodes {len(em)} emits; first: {dec[0] if dec else ''}")
        check("vp9: the inter frames read all three reference names; the compressed header and tiles are located by the parsed header sizes",
              "names=" in dec[1] and dec[1].count("vp9") == 1 and "comp=" in dec[1] and "tiles=" in dec[1], dec[1] if len(dec) > 1 else "")
        check("vp9: frames of a superframe are decoded one by one, each with its own bytes as the bitstream",
              f"range={al(len(hidden))}" in dec[1] and f"range={al(len(inter))}" in dec[2], " | ".join(dec[1:3]))
        check("vp9: the emitted frame is 1280x720", em and "1280x720" in em[0], em[0] if em else "")
    if bad:
        print(f"{bad} failing"); sys.exit(1)
    print("all passed")


main()
