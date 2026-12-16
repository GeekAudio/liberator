#!/usr/bin/env python3
"""What the display's EDID says about HDR and variable refresh (nmx_edid.h), on synthetic EDIDs, and that the framebuffer
reports it. Nothing is switched on from this: see docs/STATUS.md for why enabling needs atomic commits.
  usage: test_edid_caps.py [--old]
"""
import math, pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
INC = ROOT / "xkpi/bsdcompat/include"
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


def fix(b):
    b[127] = (-sum(b[:127])) & 0xff
    return b


def base(vmin=None, vmax=None, flags=0, ext=0):
    b = bytearray(128)
    b[:8] = bytes([0, 255, 255, 255, 255, 255, 255, 0])
    b[18], b[19] = 1, 4
    b[126] = ext
    if vmin is not None:
        d = 90
        b[d:d + 5] = bytes([0, 0, 0, 0xfd, flags])
        b[d + 5], b[d + 6] = vmin, vmax
        b[d + 10] = 0x01
    return fix(b)


def cta(blocks):
    b = bytearray(128)
    b[0], b[1], b[2] = 2, 3, 4 + sum(len(x) for x in blocks)
    p = 4
    for x in blocks:
        b[p:p + len(x)] = x
        p += len(x)
    return fix(b)


def hdr_block(eotf, cv_max=0x60, cv_avg=0x60, cv_min=0x20):
    return bytes([(7 << 5) | 6, 6, eotf, 0x01, cv_max, cv_avg, cv_min])


def colorimetry(bits):
    return bytes([(7 << 5) | 3, 5, bits, 0])


C = r'''
#include <stdio.h>
#include <stdlib.h>
#include "nmx_edid.h"
int main(int argc, char **argv) {
    uint8_t buf[512]; size_t n = fread(buf, 1, sizeof buf, stdin);
    struct nmx_edid_caps c; nmx_edid_caps(buf, n, &c);
    printf("%u %u %u %u %u %u %u %u\n", c.valid, c.hdr_eotf, c.bt2020, c.max_nits, c.min_nits_x10000, c.vrr_min_hz, c.vrr_max_hz, c.vrr_capable);
    return 0; }
'''


def main():
    old = "--old" in sys.argv
    kx = (ROOT / "xkpi/xnu/nmx_fb.cpp").read_text() if not old else subprocess.run(
        ["git", "-C", str(ROOT), "show", "c790e76:xkpi/xnu/nmx_fb.cpp"], capture_output=True, text=True).stdout
    check("the framebuffer reports the display's HDR and variable-refresh range in its registry entry",
          "nullmoth-edid-hdr-eotf" in kx and "nullmoth-edid-vrr-max-hz" in kx)
    if old:
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        (t / "e.c").write_text(C)
        r = subprocess.run(["cc", "-std=gnu11", "-w", f"-I{INC}", "-o", str(t / "e"), str(t / "e.c")], capture_output=True, text=True)
        if r.returncode:
            sys.exit(r.stderr[:2000])

        def caps(data):
            out = subprocess.run([str(t / "e")], input=bytes(data), capture_output=True).stdout.decode().split()
            return dict(zip("valid eotf bt2020 max min vmin vmax vrr".split(), map(int, out)))

        c = caps(base(48, 144))
        check("a 48-144 Hz monitor range is adaptive-sync capable", c["valid"] and c["vmin"] == 48 and c["vmax"] == 144 and c["vrr"] == 1, str(c))
        c = caps(base(59, 61))
        check("a 59-61 Hz range is a fixed-refresh monitor, not adaptive sync", c["vmax"] == 61 and c["vrr"] == 0)
        c = caps(base(48, 144, flags=2))
        check("the EDID 1.4 offset flag lifts the maximum above 255 Hz (144 + 255)", c["vmax"] == 399, str(c))
        c = caps(base())
        check("no range descriptor: no variable refresh", c["valid"] and c["vmax"] == 0 and c["vrr"] == 0)
        bad_ck = bytearray(base(48, 144)); bad_ck[127] ^= 0x55
        c = caps(bad_ck)
        check("a base block with a bad checksum is not parsed at all", c["valid"] == 0 and c["vmax"] == 0)
        c = caps(b"\x00" * 128)
        check("a block that is not an EDID is refused", c["valid"] == 0)
        e = base(48, 144, ext=1) + cta([hdr_block(0x05, cv_max=0x60), colorimetry(0xe0)])
        c = caps(e)
        check("an HDR static metadata block: SDR and ST 2084 (PQ), 400 nits for code 0x60, BT.2020 listed",
              c["eotf"] == 0x05 and c["max"] == 400 and c["bt2020"] == 1, str(c))
        e = base(48, 144, ext=1) + cta([hdr_block(0x0f, cv_max=0x73)])
        c = caps(e)
        want = round(50 * 2 ** (0x73 / 32))
        check("the luminance code 50*2^(cv/32) is read to within 1 nit (code 0x73 ~ %d nits)" % want, abs(c["max"] - want) <= 1 and c["eotf"] == 0x0f, str(c))
        e = base(0 + 48, 144, ext=1) + cta([bytes([(2 << 5) | 1, 0x01])])
        c = caps(e)
        check("a CTA block with no HDR data block: no HDR", c["eotf"] == 0 and c["valid"] == 1)
        ck = bytearray(cta([hdr_block(0x05)])); ck[127] ^= 1
        c = caps(base(48, 144, ext=1) + ck)
        check("an extension block with a bad checksum is skipped", c["eotf"] == 0)
        c = caps((base(48, 144, ext=2) + cta([hdr_block(0x04)]))[:128 * 2])
        check("an extension count larger than the data given reads only what is there", c["valid"] == 1 and c["eotf"] == 0x04)
    print(f"current: {'FAILED' if bad else 'all passed'} ({bad} failing)")
    sys.exit(1 if bad else 0)


main()
