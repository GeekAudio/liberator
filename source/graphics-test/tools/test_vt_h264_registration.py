#!/usr/bin/env python3
"""The H.264 and H.265 claims in libnmxvt (video/vt/nmx_vtdec.c): registered only where the system has no hardware H.264 decoder of its own, asked before ours is registered,
never marked as an opt-in codec, parameter sets from the avcC box fed first, and Mesa's H.264 decode enabled only by an explicit switch in the userland recipe.
  usage: test_vt_h264_registration.py [--old]
"""
import pathlib, re, subprocess, sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
BEFORE = "5376da2"
bad = 0


def check(name, ok):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name)


rev = "--old" in sys.argv
src = (subprocess.run(["git", "-C", str(ROOT), "show", f"{BEFORE}:video/vt/nmx_vtdec.c"], capture_output=True, text=True).stdout if rev else (ROOT / "video/vt/nmx_vtdec.c").read_text())
check("H.264 is a codec of this decoder (avcC box read, NMXVT-gated registration entry)", "NMX_VT_H264" in src and "avcC" in src)
i, j = src.find("hw_h264 = VTIsHardwareDecodeSupported"), src.find("reg = (RegFn)dlsym")
check("the system's hardware H.264 support is asked before any decoder of ours is registered", 0 < i < j and i < src.find("reg(c, info"))
check("H.264 is skipped when the system has a hardware decoder for it (Apple's own wins)", "c == NMX_VT_H264 && hw_h264" in src and "continue;" in src[src.find("c == NMX_VT_H264 && hw_h264"):][:260])
check("H.264 is not registered as a supplemental (opt-in) codec: only AV1 and VP9 are", "supp && c != NMX_VT_H264" in src)
check("the avcC parameter sets are fed to the decoder before the first sample", "avcc.nsps" in src and "on_frame_ignore" in src)
if not rev:
    check("H.265 is claimed the same way: its own hardware support is asked before ours is registered, and it is skipped where the system has a decoder",
          0 < src.find("hw_hevc = VTIsHardwareDecodeSupported(kCMVideoCodecType_HEVC)") < src.find("reg = (RegFn)dlsym") and "c == NMX_VT_HEVC && hw_hevc" in src and
          "continue;" in src[src.find("c == NMX_VT_HEVC && hw_hevc"):][:200])
    check("H.265 is not a supplemental (opt-in) codec either, and its hvcC parameter sets are fed first", "c != NMX_VT_HEVC) supp(c)" in src and "hvcc.nal[i]" in src and '"hvcC"' in src)
us = (ROOT / "tools/release_userland.sh").read_text() if not rev else ""
check("Mesa's H.264 and HEVC decode are off in the userland recipe unless NMX_VIDEO_CODECS is set", 'VIDEO_CODECS=${NMX_VIDEO_CODECS:-all_free}' in us and '-Dvideo-codecs="$VIDEO_CODECS"' in us)
if rev:
    print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
sys.exit(1 if bad else 0)
