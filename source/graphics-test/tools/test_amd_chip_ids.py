#!/usr/bin/env python3
"""Every AMD display GPU id libdrm knows has a policy row: driven by Apple, supported by safe attach, or refused with a
reason. Compiles xkpi/override/amd/nmx_amdgpu_safe.c on the host and looks every id of tools/data/amdgpu.ids up.
An id with no row is an id the log would call "unknown AMD GPU"; the arms below fail until it has one or is listed here
as out of scope with its reason.
  usage: test_amd_chip_ids.py [--old]   (--old uses the table of the revision before this change)
"""
import pathlib, re, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
AMD = ROOT / "xkpi/override/amd"
OLD_REV = "c556c91"

# ids with no row on purpose: (reason)
OUT_OF_SCOPE = {
    0x684C: "TeraScale 2 (VLIW, Juniper): amdgpu has no support below GCN 1; the goal starts at GCN 5",
    0x731E: "Navi 10 variant (RX 5700 XTB): RDNA 1 has no safe-attach family and Apple's driver drives every other Navi 10 id",
    0x1435: "Custom GPU 0932, a handheld APU of the Van Gogh generation: not a macOS target",
}

DRIVER = r'''
#include <stdio.h>
#include <stdlib.h>
#include "nmx_amdgpu_safe.h"
int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        unsigned id = strtoul(argv[i], 0, 16);
        struct nmx_amd_chip c;
        int known = nmx_amd_chip_for(id, 0xC1, &c);
        printf("%04X %d %d %d\n", id, known, nmx_amd_apple_native(id), known ? c.supported : 0);
    }
    return 0;
}
'''


def main():
    old = "--old" in sys.argv
    ids = {}
    for line in (ROOT / "tools/data/amdgpu.ids").read_text().splitlines():
        m = re.match(r"^([0-9A-F]{4}),\s*([0-9A-F]{2}),\s*(.*)$", line)
        if m:
            ids.setdefault(int(m.group(1), 16), m.group(3))
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        src = AMD / "nmx_amdgpu_safe.c"
        if old:
            (t / "nmx_amdgpu_safe.c").write_text(subprocess.run(["git", "-C", str(ROOT), "show",
                f"{OLD_REV}:xkpi/override/amd/nmx_amdgpu_safe.c"], check=True, capture_output=True, text=True).stdout)
            src = t / "nmx_amdgpu_safe.c"
        (t / "d.c").write_text(DRIVER)
        r = subprocess.run(["cc", "-std=gnu11", "-w", "-DNMX_SAFE_HOST", f"-I{AMD}", "-o", str(t / "t"), str(t / "d.c"),
                            str(src)], capture_output=True, text=True)
        if r.returncode:
            sys.exit("compile failed:\n" + r.stderr[:3000])
        extra = [0x67DF, 0x7310, 0x73BF, 0x687F]       # ids Apple's drivers match, not all in libdrm's list
        out = subprocess.run([str(t / "t")] + [f"{i:x}" for i in list(ids) + extra], capture_output=True, text=True,
                             check=True).stdout
    res = {}
    for line in out.splitlines():
        i, known, apple, sup = line.split()
        res[int(i, 16)] = (int(known), int(apple), int(sup))
    bad = 0
    uncovered = [i for i in ids if not res[i][0] and not res[i][1] and i not in OUT_OF_SCOPE]
    for i in uncovered:
        print(f"FAIL {i:04X} {ids[i]}: no row in the chip table and not an id Apple's drivers match")
    bad += len(uncovered)
    for want, label in ((0x1586, "Strix Halo (Radeon 8060S)"), (0x1114, "Krackan Point (Radeon 860M)"),
                        (0x150E, "Strix Point (Radeon 890M)"), (0x1681, "Rembrandt (Radeon 680M)"),
                        (0x15BF, "Phoenix (Radeon 780M)"), (0x7590, "Navi 44 (RX 9060 XT)"), (0x6FDF, "RX 590 GME")):
        ok = res[want][0] and res[want][2]
        bad += not ok
        print(("ok   " if ok else "FAIL ") + f"{label} {want:04X} is a supported safe-attach row")
    mi = [i for i in ids if "Instinct" in ids[i]]
    ok = bool(mi) and all((res[i][0] and not res[i][2]) or res[i][1] for i in mi)
    bad += not ok
    for i in mi:
        if not ((res[i][0] and not res[i][2]) or res[i][1]):
            print(f"     {i:04X} {ids[i]}: known={res[i][0]} supported={res[i][2]}")
    print(("ok   " if ok else "FAIL ") + f"all {len(mi)} Instinct accelerator ids are refused with a reason (no display engine) or left to Apple (Vega 10/20 ids)")
    ok = all(res[i][1] for i in (0x67DF, 0x7310, 0x73BF, 0x687F))
    bad += not ok
    print(("ok   " if ok else "FAIL ") + "Polaris 10, Navi 10, Navi 21 and Vega 10 ids stay with Apple's drivers")
    print(f"{len(ids)} ids in libdrm amdgpu.ids, {len(OUT_OF_SCOPE)} out of scope on purpose, {len(uncovered)} uncovered")
    print(f"{'old revision' if old else 'current'}: {'FAILED' if bad else 'all passed'} ({bad} failing)")
    sys.exit(1 if bad else 0)


main()
