#!/usr/bin/env python3
"""make_plist.py <NMXGPU.kext Info.plist> <out Info.plist>: the 2013 Mac Pro test bed. Turns the shipped NMXGPU plist into
one that matches ONLY the D300 in slot 1 (GFX1: 1002:6810, subsystem 106b:012b), never GFX2 (106b:012a), which keeps
Apple's driver and the screen. Apple attaches five drivers directly to GFX1, each in its own match category (measured
on macOS 26.7.1: IOFramebuffer, ATIFramebuffer, AMDSupport, AMDRadeonX4000HWServices at 65050/65051, IOAccelerator);
a code-free IOService personality at a higher score takes each category on GFX1 so none of them starts there."""
import plistlib, sys
src, out = sys.argv[1], sys.argv[2]
d = plistlib.load(open(src, "rb"))
# IONameMatch compares against the device's "compatible" list, where "GFX1" appears on the slot-1 card only.
# NOT IOPCIMatch: it accepts the vendor/device pair OR the subsystem pair, both D300s share 1002:6810, and the first
# install held Apple's drivers off BOTH cards (no display came up). IOPCIPrimaryMatch is an extra AND.
GFX1 = {"IOProviderClass": "IOPCIDevice", "IONameMatch": "GFX1", "IOPCIPrimaryMatch": "0x68101002"}
amd = next(v for v in d["IOKitPersonalities"].values() if "1002" in str(v.get("IOPCIPrimaryMatch", "")))
ours = {k: v for k, v in amd.items() if k not in ("IOPCIPrimaryMatch", "IOPCIClassMatch", "IOPCIMatch", "IOPCISubsystemMatch")}
ours.update(GFX1, IOProbeScore=70000)
p = {"NMXGPU-D300-GFX1": ours}
for cat in ("IOFramebuffer", "ATIFramebuffer", "AMDSupport", "AMDRadeonX4000HWServices", "IOAccelerator"):
    p["hold-" + cat] = dict(GFX1, CFBundleIdentifier="com.apple.kpi.iokit", IOClass="IOService",
                            IOMatchCategory=cat, IOProbeScore=70000)
d["IOKitPersonalities"] = p
plistlib.dump(d, open(out, "wb"))
print("personalities:", ", ".join(p))
