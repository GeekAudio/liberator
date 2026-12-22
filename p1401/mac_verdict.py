"""An honest per-model verdict for every Intel Mac model the project has researched, and the boot gate for 32-bit machines.

MODELS maps a model id to (CPU generation, GPU family, has a T2 chip, step key). The CPU generation and GPU are the OCLP
dataset values; the step key is the project's own work item for that model (S1-S9, see the Mac coverage notes). The verdict is
computed from those fields, never typed per model, so a model added to the table gets one automatically.

Only MacPro6,1 is known to run macOS 27. Every other verdict is a statement about the blocker, not a promise: a verdict that
is not "proven" has not been run on that model.
"""

MODELS = {
    'MacBook1,1': ('yonah', 'GMA950', False, '-'),
    'MacBook2,1': ('conroe', 'GMA950', False, '-'),
    'MacBook3,1': ('conroe', 'GMA X3100', False, '-'),
    'MacBook4,1': ('penryn', 'GMA X3100', False, 'S9'),
    'MacBook5,1': ('penryn', 'NVIDIA Tesla', False, 'S9'),
    'MacBook5,2': ('penryn', 'NVIDIA Tesla', False, 'S9'),
    'MacBook6,1': ('penryn', 'NVIDIA Tesla', False, 'S9'),
    'MacBook7,1': ('penryn', 'NVIDIA Tesla', False, 'S9'),
    'MacBook8,1': ('broadwell', 'Intel HD6000', False, 'S1 S4 S5 S6'),
    'MacBook9,1': ('skylake', 'Intel HD52x/53x', False, 'S1 S4 S5 S6'),
    'MacBook10,1': ('kaby_lake', 'Intel HD6xx', False, 'S1 S4 S5 S6'),
    'MacBookAir1,1': ('conroe', 'GMA X3100', False, '-'),
    'MacBookAir2,1': ('penryn', 'NVIDIA Tesla', False, 'S9'),
    'MacBookAir3,1': ('penryn', 'NVIDIA Tesla', False, 'S9'),
    'MacBookAir3,2': ('penryn', 'NVIDIA Tesla', False, 'S9'),
    'MacBookAir4,1': ('sandy_bridge', 'Intel HD3000', False, 'S9'),
    'MacBookAir4,2': ('sandy_bridge', 'Intel HD3000', False, 'S9'),
    'MacBookAir5,1': ('ivy_bridge', 'Intel HD4000', False, 'S1 S2 S6'),
    'MacBookAir5,2': ('ivy_bridge', 'Intel HD4000', False, 'S1 S2 S6'),
    'MacBookAir6,1': ('haswell', 'Intel HD4x00/5000', False, 'S1 S2 S6'),
    'MacBookAir6,2': ('haswell', 'Intel HD4x00/5000', False, 'S1 S2 S6'),
    'MacBookAir7,1': ('broadwell', 'Intel HD6000', False, 'S1 S2 S6'),
    'MacBookAir7,2': ('broadwell', 'Intel HD6000', False, 'S1 S2 S6'),
    'MacBookAir8,1': ('coffee_lake', 'Intel UHD6xx', True, 'S5 S7 S8'),
    'MacBookAir8,2': ('coffee_lake', 'Intel UHD6xx', True, 'S5 S7 S8'),
    'MacBookAir9,1': ('ice_lake', 'Intel Iris+', True, 'S5 S7 S8'),
    'MacBookPro1,1': ('yonah', 'ATI R500', False, '-'),
    'MacBookPro1,2': ('yonah', 'ATI R500', False, '-'),
    'MacBookPro2,1': ('conroe', 'ATI R500', False, '-'),
    'MacBookPro2,2': ('conroe', 'ATI R500', False, '-'),
    'MacBookPro3,1': ('conroe', 'NVIDIA Tesla', False, '-'),
    'MacBookPro4,1': ('penryn', 'NVIDIA Tesla', False, 'S9'),
    'MacBookPro5,1': ('penryn', 'NVIDIA Tesla', False, 'S9'),
    'MacBookPro5,2': ('penryn', 'NVIDIA Tesla', False, 'S9'),
    'MacBookPro5,3': ('penryn', 'NVIDIA Tesla', False, 'S9'),
    'MacBookPro5,4': ('penryn', 'NVIDIA Tesla', False, 'S9'),
    'MacBookPro5,5': ('penryn', 'NVIDIA Tesla', False, 'S9'),
    'MacBookPro6,1': ('nehalem', 'Intel Iron Lake', False, 'S9'),
    'MacBookPro6,2': ('nehalem', 'Intel Iron Lake', False, 'S9'),
    'MacBookPro7,1': ('penryn', 'NVIDIA Tesla', False, 'S9'),
    'MacBookPro8,1': ('sandy_bridge', 'Intel HD3000', False, 'S9'),
    'MacBookPro8,2': ('sandy_bridge', 'Intel HD3000', False, 'S9'),
    'MacBookPro8,3': ('sandy_bridge', 'Intel HD3000', False, 'S9'),
    'MacBookPro9,1': ('ivy_bridge', 'Intel HD4000', False, 'S1 S2 S6'),
    'MacBookPro9,2': ('ivy_bridge', 'Intel HD4000', False, 'S1 S2 S6'),
    'MacBookPro10,1': ('ivy_bridge', 'Intel HD4000', False, 'S1 S2 S6'),
    'MacBookPro10,2': ('ivy_bridge', 'Intel HD4000', False, 'S1 S2 S6'),
    'MacBookPro11,1': ('haswell', 'Intel HD4x00/5000', False, 'S1 S2 S6'),
    'MacBookPro11,2': ('haswell', 'Intel HD4x00/5000', False, 'S1 S2 S6'),
    'MacBookPro11,3': ('haswell', 'Intel HD4x00/5000', False, 'S1 S2 S6'),
    'MacBookPro11,4': ('haswell', 'Intel HD4x00/5000', False, 'S1 S2 S6'),
    'MacBookPro11,5': ('haswell', 'Intel HD4x00/5000', False, 'S1 S3 S6'),
    'MacBookPro12,1': ('broadwell', 'Intel HD6000', False, 'S1 S4 S5 S6'),
    'MacBookPro13,1': ('skylake', 'Intel HD52x/53x', False, 'S1 S4 S5 S6'),
    'MacBookPro13,2': ('skylake', 'Intel HD52x/53x', False, 'S1 S4 S5 S6'),
    'MacBookPro13,3': ('skylake', 'Intel HD52x/53x', False, 'S1 S4 S5 S6'),
    'MacBookPro14,1': ('kaby_lake', 'Intel HD6xx', False, 'S1 S4 S5 S6'),
    'MacBookPro14,2': ('kaby_lake', 'Intel HD6xx', False, 'S1 S4 S5 S6'),
    'MacBookPro14,3': ('kaby_lake', 'Intel HD6xx', False, 'S1 S4 S5 S6'),
    'MacBookPro15,1': ('coffee_lake', 'Intel UHD6xx', True, 'S5 S7 S8'),
    'MacBookPro15,2': ('coffee_lake', 'Intel UHD6xx', True, 'S5 S7 S8'),
    'MacBookPro15,3': ('coffee_lake', 'Intel UHD6xx', True, 'S5 S7 S8'),
    'MacBookPro15,4': ('coffee_lake', 'Intel UHD6xx', True, 'S5 S7 S8'),
    'MacBookPro16,1': ('coffee_lake', 'Intel UHD6xx', True, 'S5 S7 S8'),
    'MacBookPro16,2': ('ice_lake', 'Intel Iris+', True, 'S5 S7 S8'),
    'MacBookPro16,3': ('coffee_lake', 'Intel UHD6xx', True, 'S5 S7 S8'),
    'MacBookPro16,4': ('coffee_lake', 'Intel UHD6xx', True, 'S5 S7 S8'),
    'iMac4,1': ('yonah', 'ATI R500', False, '-'),
    'iMac4,2': ('yonah', 'GMA950', False, '-'),
    'iMac5,1': ('conroe', 'ATI R500', False, '-'),
    'iMac5,2': ('conroe', 'GMA950', False, '-'),
    'iMac6,1': ('conroe', 'ATI R500', False, '-'),
    'iMac7,1': ('core2', 'AMD TeraScale1', False, 'S9'),
    'iMac8,1': ('penryn', 'AMD TeraScale1', False, 'S9'),
    'iMac9,1': ('penryn', 'NVIDIA Tesla', False, 'S9'),
    'iMac10,1': ('penryn', 'AMD TeraScale1', False, 'S9'),
    'iMac11,1': ('nehalem', 'AMD TeraScale1', False, 'S9'),
    'iMac11,2': ('nehalem', 'AMD TeraScale1', False, 'S9'),
    'iMac11,3': ('nehalem', 'AMD TeraScale1', False, 'S9'),
    'iMac12,1': ('sandy_bridge', 'Intel HD3000', False, 'S9'),
    'iMac12,2': ('sandy_bridge', 'Intel HD3000', False, 'S9'),
    'iMac13,1': ('ivy_bridge', 'Intel HD4000', False, 'S1 S2 S6'),
    'iMac13,2': ('ivy_bridge', 'Intel HD4000', False, 'S1 S2 S6'),
    'iMac13,3': ('ivy_bridge', 'Intel HD4000', False, 'S1 S2 S6'),
    'iMac14,1': ('haswell', 'Intel HD4x00/5000', False, 'S1 S2 S6'),
    'iMac14,2': ('haswell', 'Intel HD4x00/5000', False, 'S1 S2 S6'),
    'iMac14,3': ('haswell', 'Intel HD4x00/5000', False, 'S1 S2 S6'),
    'iMac14,4': ('haswell', 'Intel HD4x00/5000', False, 'S1 S2 S6'),
    'iMac15,1': ('haswell', 'Intel HD4x00/5000', False, 'S1 S3 S6'),
    'iMac16,1': ('broadwell', 'Intel HD6000', False, 'S1 S2 S6'),
    'iMac16,2': ('broadwell', 'Intel HD6000', False, 'S1 S2 S6'),
    'iMac17,1': ('skylake', 'Intel HD52x/53x', False, 'S1 S3 S6'),
    'iMac18,1': ('kaby_lake', 'Intel HD6xx', False, 'S1 S4 S5 S6'),
    'iMac18,2': ('kaby_lake', 'Intel HD6xx', False, 'S1 S4 S5 S6'),
    'iMac18,3': ('kaby_lake', 'Intel HD6xx', False, 'S1 S4 S5 S6'),
    'iMac19,1': ('coffee_lake', 'Intel UHD6xx', False, 'S5'),
    'iMac19,2': ('coffee_lake', 'Intel UHD6xx', False, 'S5'),
    'iMac20,1': ('comet_lake', 'Intel UHD630', True, 'S5 S7 S8'),
    'iMac20,2': ('comet_lake', 'Intel UHD630', True, 'S5 S7 S8'),
    'iMacPro1,1': ('skylake', 'AMD Vega', True, 'S5 S7 S8'),
    'Macmini1,1': ('yonah', 'GMA950', False, '-'),
    'Macmini2,1': ('conroe', 'GMA950', False, '-'),
    'Macmini3,1': ('penryn', 'NVIDIA Tesla', False, 'S9'),
    'Macmini4,1': ('penryn', 'NVIDIA Tesla', False, 'S9'),
    'Macmini5,1': ('sandy_bridge', 'Intel HD3000', False, 'S9'),
    'Macmini5,2': ('sandy_bridge', 'Intel HD3000', False, 'S9'),
    'Macmini5,3': ('sandy_bridge', 'Intel HD3000', False, 'S9'),
    'Macmini6,1': ('ivy_bridge', 'Intel HD4000', False, 'S1 S2 S6'),
    'Macmini6,2': ('ivy_bridge', 'Intel HD4000', False, 'S1 S2 S6'),
    'Macmini7,1': ('haswell', 'Intel HD4x00/5000', False, 'S1 S2 S6'),
    'Macmini8,1': ('coffee_lake', 'Intel UHD6xx', True, 'S5 S7 S8'),
    'MacPro1,1': ('conroe', 'NVIDIA Curie', False, '-'),
    'MacPro2,1': ('conroe', 'NVIDIA Curie', False, '-'),
    'MacPro3,1': ('penryn', 'AMD TeraScale1', False, 'S9'),
    'MacPro4,1': ('nehalem', 'NVIDIA Tesla', False, 'S9'),
    'MacPro5,1': ('nehalem', 'AMD TeraScale2', False, 'S9'),
    'MacPro6,1': ('ivy_bridge', 'AMD GCN1', False, 'S6'),
    'MacPro7,1': ('coffee_lake', 'AMD Polaris', True, 'S5 S7 S8'),
    'Xserve1,1': ('conroe', 'ATI R500', False, '-'),
    'Xserve2,1': ('penryn', 'ATI ES1000-class R500 (no Metal) ; PCIe slot allows a Metal card', False, 'S9'),
    'Xserve3,1': ('nehalem', 'NVIDIA Tesla', False, 'S9'),
}

PROVEN = {"MacPro6,1"}
# A Mac Pro or Xserve takes a PCIe card: the route is to fit a Polaris card and then follow the MacPro6,1 path.
GPU_SWAP = {"MacPro3,1", "MacPro4,1", "MacPro5,1", "Xserve2,1", "Xserve3,1"}
# Machines whose firmware is 32-bit EFI. The 1,1 and 2,1 Mac Pros are named by a forum report (64-bit CPU, 32-bit EFI); the
# Yonah models are 32-bit by their CPU. The other pre-2008 models are UNVERIFIED and not listed.
EFI32_BY_REPORT = {"MacPro1,1", "MacPro2,1"}
NO_SSE41 = {"conroe", "core2"}


def verdict(model):
    """Returns (code, reason). Codes: proven, gpu-swap, cannot, no-metal, t2-untested, spi-untested, driver-carry-untested."""
    cpu, gpu, t2, steps = MODELS[model]
    if model in PROVEN:
        return "proven", "runs the newest macOS to the desktop (measured)"
    if cpu == "yonah":
        return "cannot", "Core Solo/Duo cannot run the x86_64-only kernel (32-bit CPU)"
    if cpu in NO_SSE41:
        return "cannot", "no SSE4.1, which 27 needs; software emulation is too slow to use"
    if model in GPU_SWAP:
        return "gpu-swap", "stock GPU has no Metal; fit a Polaris card and follow the MacPro6,1 path (untested on this model)"
    if "S9" in steps:
        return "no-metal", "no Metal GPU, and 27 userspace needs Metal; software rendering is not working yet"
    if t2:
        return "t2-untested", "T2 chip with OpenCore is not working (OCLP #1136); T2 audio has no route"
    if "S4" in steps:
        return "spi-untested", "SPI keyboard and trackpad carried from Tahoe, untested on hardware"
    return "driver-carry-untested", "GPU driver must be carried from Tahoe and re-linked for 27; not run on this model"


def boot_gate(model):
    """None when the firmware and CPU can start the installer, else why not. 32-bit EFI cannot load the 64-bit OpenCore
    the project builds, and a 32-bit CPU cannot run the 64-bit kernel."""
    cpu = MODELS[model][0]
    if cpu == "yonah":
        return "32-bit CPU and 32-bit EFI: 27 has no 32-bit kernel"
    if model in EFI32_BY_REPORT:
        return "64-bit CPU but 32-bit EFI: the installer's 64-bit OpenCore cannot be loaded, and its NVIDIA cards have no GOP"
    return None


def table():
    """One line per model: id, verdict code, reason. This is the text shown to a user and checked by the tests."""
    return [(m,) + verdict(m) for m in sorted(MODELS)]


def js_table():
    """The JavaScript block the Mac app's app.js carries (MAC_REASONS, MAC_MODELS, MAC_GATE and macVerdict). The app's test
    regenerates this and fails if app.js differs, so the two cannot drift."""
    import json  # noqa: PLC0415
    reasons, idx, mods = [], {}, {}
    for m, c, w in table():
        if (c, w) not in idx:
            idx[(c, w)] = len(reasons)
            reasons.append([c, w])
        mods[m] = idx[(c, w)]
    gate = {m: boot_gate(m) for m in MODELS if boot_gate(m)}
    return ("  // Per-model verdicts, generated from p1401/mac_verdict.py: MAC_MODELS maps a model to an entry of MAC_REASONS [code, text].\n"
            "  // Only MacPro6,1 is proven; every other entry names the blocker.\n"
            "  const MAC_REASONS = %s;\n  const MAC_MODELS = %s;\n  const MAC_GATE = %s;\n"
            "  function macVerdict(model) {\n    const i = MAC_MODELS[model]; if (i === undefined) return \"\";\n"
            "    return (MAC_GATE[model] ? MAC_GATE[model] + \". \" : \"\") + MAC_REASONS[i][1];\n  }\n"
            % (json.dumps(reasons), json.dumps(mods, separators=(",", ":")), json.dumps(gate)))
