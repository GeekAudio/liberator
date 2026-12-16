#!/usr/bin/env python3
"""Intel stolen memory (xkpi/override/src/nmx_intel_stolen.c): what i915 is told about the firmware's reserved RAM.

Builds the real nmx_intel_stolen.c on the host against stub PCI config space and runs its SYSINIT for the machines the
field reports describe. With --old it builds the revision before this change from git, to show the arms that fail on it.
  Arrow Lake-H 7D51 (HONOR MagicBook), Arrow Lake 7D67: BSM reads 0 under Linux too, and i915 does not need it
  Alder Lake-P 46A6 (log: base 0x4c800000, size 0x3c00000): the early quirk is used
  Tiger Lake 9A60, Rocket Lake 4C8A: 64-bit BSM at 0xC0/0xC4
  usage: test_intel_stolen.py [--old]
"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
REL = "xkpi/override/src/nmx_intel_stolen.c"
OLD_REV = "c556c91"

STUBS = {
    "linux/kernel.h": "#include <stdint.h>\n#include <stdio.h>\ntypedef uint64_t vm_paddr_t;\n",
    "linux/ioport.h": "",
    "sys/kernel.h": "#define SI_SUB_KLD 0\n#define SI_ORDER_ANY 0\n"
                    "#define SYSINIT(n, a, b, f, arg) void (*sysinit_##n)(void *) = f;\n",
    "nmx_xnu.h": "void *nmx_xnu_pci_find(int, int, int, int);\nuint32_t nmx_xnu_pci_read(void *, int, int);\n",
}

DRIVER = r'''
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
extern uint64_t intel_graphics_stolen_base, intel_graphics_stolen_size;
extern void (*sysinit_nmx_intel_stolen)(void *);
static uint32_t cfg[256];
static int present;
void *nmx_xnu_pci_find(int a, int b, int c, int d) { return present ? cfg : NULL; }
uint32_t nmx_xnu_pci_read(void *dev, int off, int len) {
    uint32_t v = 0; memcpy(&v, (char *)cfg + off, len); return v; }
int main(int argc, char **argv) {
    /* argv: device bsm5c bsmc0 bsmc4 ggc */
    present = 1;
    uint16_t id = strtoul(argv[1], 0, 16); uint32_t b5c = strtoul(argv[2], 0, 16), c0 = strtoul(argv[3], 0, 16),
             c4 = strtoul(argv[4], 0, 16); uint16_t ggc = strtoul(argv[5], 0, 16);
    cfg[0] = 0x8086 | (uint32_t)id << 16;
    memcpy((char *)cfg + 0x5c, &b5c, 4); memcpy((char *)cfg + 0xc0, &c0, 4); memcpy((char *)cfg + 0xc4, &c4, 4);
    memcpy((char *)cfg + 0x50, &ggc, 2);
    sysinit_nmx_intel_stolen(0);
    printf("base=0x%llx size=0x%llx\n", (unsigned long long)intel_graphics_stolen_base,
           (unsigned long long)intel_graphics_stolen_size);
    return 0;
}
'''


def build(old, t):
    t = pathlib.Path(t)
    for name, text in STUBS.items():
        (t / "inc" / name).parent.mkdir(parents=True, exist_ok=True)
        (t / "inc" / name).write_text(text)
    if old:
        src = subprocess.run(["git", "-C", str(ROOT), "show", f"{OLD_REV}:{REL}"], check=True, capture_output=True,
                             text=True).stdout
    else:
        src = (ROOT / REL).read_text()
    (t / "stolen.c").write_text(src.replace("printf(", "(void)snprintf(0, 0, "))     # the log text is not under test
    (t / "driver.c").write_text(DRIVER)
    r = subprocess.run(["cc", "-std=gnu11", "-w", f"-I{t / 'inc'}", f"-I{ROOT / 'xkpi/override/src'}", "-o",
                        str(t / "t"), str(t / "stolen.c"), str(t / "driver.c")], capture_output=True, text=True)
    if r.returncode:
        sys.exit("compile failed:\n" + r.stderr[:3000])
    return t / "t"


# (name, device, bsm@5C, bsm@C0, bsm@C4, ggc, want base, want size)
ARMS = [
    ("Arrow Lake-H 7D51 with BSM zero reports no early-quirk memory (i915 takes it from the BAR)",
     0x7d51, 0, 0, 0, 0x04c0, 0, 0),
    ("Arrow Lake 7D67 with BSM zero reports no early-quirk memory", 0x7d67, 0, 0, 0, 0x04c0, 0, 0),
    ("Meteor Lake 7D55 is never given a fake 128 MiB region at address 0", 0x7d55, 0, 0, 0, 0x0400, 0, 0),
    ("Alder Lake-P 46A6 base 0x4c800000, 60 MiB (GMS 0xFE: the field report's log)", 0x46a6, 0, 0x4c800000, 0, 0xfe00,
     0x4c800000, 60 << 20),
    ("Tiger Lake 9A60: 64-bit BSM with a high dword", 0x9a60, 0, 0x80000000, 0x1, 0x0100, 0x180000000, 32 << 20),
    ("Rocket Lake 4C8A: BSM only at 0x5C is used when 0xC0 is zero", 0x4c8a, 0x7b000000, 0, 0, 0x0200, 0x7b000000,
     64 << 20),
    ("a base on an exact 4 GiB multiple (low dword zero, high dword set) is kept", 0x9a60, 0, 0, 0x2, 0x0100,
     0x200000000, 32 << 20),
    ("a Gen9 part with a base but GMS zero reports no memory", 0x5917, 0x7a000000, 0, 0, 0x0000, 0, 0),
    ("a Gen9 part with GMS but no base reports no memory (was a region at address 0)", 0x5917, 0, 0, 0, 0x0100, 0, 0),
]


def main():
    old = "--old" in sys.argv
    with tempfile.TemporaryDirectory() as t:
        exe = build(old, t)
        bad = 0
        for name, dev, b5c, c0, c4, ggc, wbase, wsize in ARMS:
            out = subprocess.run([str(exe), f"{dev:x}", f"{b5c:x}", f"{c0:x}", f"{c4:x}", f"{ggc:x}"],
                                 capture_output=True, text=True, check=True).stdout.strip()
            want = f"base=0x{wbase:x} size=0x{wsize:x}"
            ok = out == want
            bad += not ok
            print(("ok   " if ok else "FAIL ") + name + f"  [got {out}; want {want}]")
    print(f"{'old revision' if old else 'current'}: {len(ARMS) - bad} passed, {bad} failed")
    sys.exit(1 if bad else 0)


main()
