"""Real Macs (APL-AF4): which of a legacy component's Apple files this Mac's own Apple-sealed older volume holds. PLAN ONLY.

OCLP-style root patches put Apple's own older kexts and frameworks back on a newer macOS. Those files must come from Apple
(never from a rehosted patch package): first from the Mac's own older macOS volume, found and proven the same way as
AppleHDA (apple_volume: a mounted volume Apple has sealed, whose SystemVersion is the macOS the component last shipped in).
This module only RESOLVES the file list against such a volume and reports what is there and what is missing; nothing is
copied or installed. Which macOS last shipped each component, and the file names, are UNVERIFIED until the census on a
real volume (they are from public documentation and knowledge of the component names, not from any patch payload).
"""
import os

from p1401 import apple_volume as av

# component -> last macOS major that shipped it, and the paths (below the volume root). UNVERIFIED.
COMPONENTS = {
    "broadcom-wifi-legacy": {"major": 13, "files": [
        "System/Library/Extensions/IO80211FamilyLegacy.kext",
        "System/Library/Extensions/IO80211FamilyLegacy.kext/Contents/PlugIns/AirPortBrcm4360.kext",
        "System/Library/Extensions/IO80211FamilyLegacy.kext/Contents/PlugIns/AirPortBrcm4331.kext",
        "System/Library/Extensions/IO80211FamilyLegacy.kext/Contents/PlugIns/AirPortBrcmNIC.kext"]},
    "kepler-graphics": {"major": 11, "files": [
        "System/Library/Extensions/GeForce.kext",
        "System/Library/Extensions/NVDAGK100Hal.kext",
        "System/Library/Extensions/NVDAResman.kext"]},
    "ivy-bridge-graphics": {"major": 11, "files": [
        "System/Library/Extensions/AppleIntelHD4000Graphics.kext",
        "System/Library/Extensions/AppleIntelFramebufferCapri.kext"]},
}


def resolve(component, roots=("/Volumes",), seal=None):
    """{component, major, volume, version, build, present, missing} from the newest sealed volume of that macOS major, or
    {component, major, volume: None, reason, looked} when there is none. Never reads past existence; never copies."""
    spec = COMPONENTS.get(component)
    if not spec:
        raise KeyError(f"{component} is not a component this plan knows")
    seal = seal or av.seal_state
    looked, best = [], None
    seen = set()
    for root in roots:
        for vol in av._volumes(root):
            real = os.path.realpath(vol)
            if real in seen:
                continue
            seen.add(real)
            ver = av.system_version(vol)
            name = os.path.basename(vol) or "/"
            if not ver:
                looked.append(f"{name}: no SystemVersion")
                continue
            if ver[0].split(".")[0] != str(spec["major"]):
                looked.append(f"{name}: macOS {ver[0]}, not {spec['major']}")
                continue
            st = seal(vol)
            if st != "sealed":
                looked.append(f"{name}: " + (av.BROKEN_NOTE if st == "broken" else f"seal {st}"))
                continue
            key = [int(x) for x in ver[0].split(".") if x.isdigit()]
            if best is None or key > best[0]:
                best = (key, vol, ver)
    if best is None:
        return {"component": component, "major": spec["major"], "volume": None, "looked": looked,
                "reason": f"no Apple-sealed macOS {spec['major']} volume on this Mac"}
    _, vol, ver = best
    present = [f for f in spec["files"] if os.path.exists(os.path.join(vol, f))]
    return {"component": component, "major": spec["major"], "volume": vol, "version": ver[0], "build": ver[1],
            "present": present, "missing": [f for f in spec["files"] if f not in present], "looked": looked}
