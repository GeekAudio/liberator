#!/usr/bin/env python3
"""The Meteor/Arrow/Lunar Lake id lists of the port agree with Linux 6.14 and with each other: nmx_intel_route.h (which
driver is offered the device), the xe force_probe string in nmx_xe_module.c, and include/drm/intel/pciids.h of 6.14.
usage: test_intel_route.py <pciids.h from 6.14>. A mutant header with one id dropped must be caught."""
import pathlib, re, sys
ROOT = pathlib.Path(__file__).resolve().parents[1]
fails = 0
def arm(name, ok, detail=""):
    global fails
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else f" ({detail})"))
    fails += not ok

def pciids(text, macro, seen=None):
    """ids a pciids.h macro expands to, following nested INTEL_*_IDS references"""
    m = re.search(r"#define " + macro + r"\(MACRO__, \.\.\.\)(.*?)(?:\n\n|\n#define|\n/\*)", text, re.S)
    if not m:
        raise SystemExit(f"{macro} not in pciids.h")
    body = m.group(1)
    ids = {int(x, 16) for x in re.findall(r"MACRO__\((0x[0-9A-Fa-f]{4})", body)}
    for sub in re.findall(r"(INTEL_[A-Z0-9_]+_IDS)\(MACRO__", body):
        ids |= pciids(text, sub)
    return ids

def header_ids(text, fn):
    body = text[text.index(fn):]
    body = body[:body.index("\n}\n")]
    return {int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]{4})", body)}

pci = pathlib.Path(sys.argv[1]).read_text()
hdr = (ROOT / "xkpi/bsdcompat/include/nmx_intel_route.h").read_text()
mod = (ROOT / "xkpi/override/xe/nmx_xe_module.c").read_text()
mtl_arl = pciids(pci, "INTEL_MTL_IDS") | pciids(pci, "INTEL_ARL_IDS")
lnl = pciids(pci, "INTEL_LNL_IDS")
ptl = pciids(pci, "INTEL_PTL_IDS")
h_mtl = header_ids(hdr, "nmx_intel_is_mtl_arl(unsigned int dev)")
h_lnl = header_ids(hdr, "nmx_intel_is_lnl(unsigned int dev)")
fp = re.search(r'#define NMX_XE_FORCE_PROBE ((?:"[^"]*"\s*\\?\s*)+)', mod).group(1)
forced = {int(x, 16) for x in re.findall(r"[0-9a-fA-F]{4}", "".join(re.findall(r'"([^"]*)"', fp)))}

arm(f"route header Meteor/Arrow Lake ids = 6.14 INTEL_MTL_IDS+INTEL_ARL_IDS ({len(mtl_arl)})", h_mtl == mtl_arl,
    f"missing {sorted(map(hex, mtl_arl - h_mtl))} extra {sorted(map(hex, h_mtl - mtl_arl))}")
arm(f"route header Lunar Lake ids = 6.14 INTEL_LNL_IDS ({len(lnl)})", h_lnl == lnl)
arm("xe force_probe = Panther Lake + Meteor/Arrow Lake, nothing else", forced == ptl | mtl_arl,
    f"diff {sorted(map(hex, forced ^ (ptl | mtl_arl)))}")
asked = {0x7D40, 0x7D45, 0x7D55, 0x7DD5, 0x7D67, 0x7D41, 0x7D51}
arm("every id in the request is routed", asked <= h_mtl and {0x6420, 0x64A0, 0x64B0} <= h_lnl)
mutant = hdr.replace("case 0x7D67: ", "", 1)
arm("negative: a header missing 7D67 is caught", header_ids(mutant, "nmx_intel_is_mtl_arl(unsigned int dev)") != mtl_arl)
print(f"{fails} failed")
sys.exit(1 if fails else 0)
