#!/usr/bin/env python3
"""Make a NullMoth v3 kit (macOS 27) from a configuration that has booted macOS 27.2.

    python3 tools/build/v3_kit.py make <config.plist> <Kexts dir> <out kit dir>
    python3 tools/build/v3_kit.py diff <built EFI dir> <config.plist> <Kexts dir> <kit dir>
    python3 tools/build/v3_kit.py package <kit dir> system|driver|driver_test|laydown <package folder> <installer file name>
    python3 tools/build/v3_kit.py scan <folder> [<folder> ...]
    python3 tools/build/v3_kit.py kept <kit manifest json>
    python3 tools/build/v3_kit.py routes

make copies the kexts SPEC names out of that EFI and writes v3-kit.json with the MinKernel, MaxKernel and executable
each one booted with, the boot-args SPEC allows, and the values SPEC copies. Only what SPEC names goes into the kit:
the reference machine's own drivers (its fan controller, its GPU) are not part of a macOS 27 build for another PC.
The kit is written outside this repository and is never committed (it holds the macOS 27 kexts).

diff compares a built EFI with the reference, the same check tests/test_v3_macos27.py runs.

scan is the release gate for Apple code: it walks every folder given and exits 1 if anything in it is Apple's: a kext,
bundle or framework (bundle identifier com.apple.*, or a version.plist carrying Apple's BuildVersion or SourceVersion), a
dyld shared cache, a Mach-O signed with a com.apple.* identifier or carrying Apple's build stamp, or a bsdiff patch file
(a recipe against an Apple base; it is listed with how many literal bytes it carries, and an entry in OWN_DELTAS clears
it). Apple's own code is downloaded from Apple on the user's machine, never shipped. make and package run the same scan
and stop on the first four kinds; a patch file alone does not stop them.

routes prints where each Apple item the Beta 7 kit carried (AppleRTC, the driverkit dyld cache, auxkcload, the laydown
deltas) now comes from. A reference whose AppleRTC is Apple's makes a kit with no copy of it and an "apple_fetch" row.

kept checks a kit manifest against kit/kept-components.json: no component that worked in an earlier kit may leave the
manifest unless the list records the proof for its replacement.

package copies a package folder into a made kit as "system" or "driver" and names it and its installer in the
manifest. Golden Gate's finish step runs both installers from macOS 26 against the macOS 27 volumes, the system
package first, and refuses a kit that lacks either (p1401/golden_gate.py system_source).
"""
import json
import os
import plistlib
import re
import shutil
import sys

HERE = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, HERE)
from p1401 import v3_macos27  # noqa: E402

# name -> how the build uses it. Every PC that takes macOS 27 needs the first group; the rest follow the hardware.
SPEC = [
    {"name": "a2x_exec_hook.kext", "when": "always", "position": "first"},
    {"name": "Lilu.kext", "when": "always", "position": "first"},
    # The NVIDIA kernel driver. On macOS 26 it loads from /Library/Extensions; on 27 the boot loader injects it, before
    # the platform kexts as the reference has it. "optional": a reference without it still makes a kit.
    {"name": "NVRM.kext", "when": "always", "position": "end", "optional": True},
    {"name": "A2XACPIPlatform.kext", "when": "always", "position": "end"},
    {"name": "NetArm2x86IOAPIC.kext", "when": "always", "position": "end"},
    {"name": "AppleRTC.kext", "when": "always", "position": "end"},
    {"name": "efiruntime.kext", "when": "always", "position": "end"},
    {"name": "efinvram.kext", "when": "always", "position": "end"},
    {"names": ["A2XSMBIOS.kext", "smbios.kext"], "when": "always", "position": "end"},
    {"name": "NativeUSBHIDRoute.kext", "when": "always", "position": "end"},
    {"name": "BlueToolFixup.kext", "when": "present", "position": "after-lilu", "needs_lilu": True},
    # Realtek Bluetooth adapters (USB vendor 0BDA): the firmware loader macOS 27.2 needs for them.
    {"name": "RealtekBluetoothFirmware.kext", "when": "ids", "section": "Bluetooth", "ids": ["0BDA-"],
     "position": "end", "needs_lilu": True},
]
# Kexts the macOS 26 build carries that must not load on 27 (the reference stops each at 26.99.99).
CAPS = ["AMFIPass.kext", "AppleALC.kext", "NVMeFix.kext", "RestrictEvents.kext", "WhateverGreen.kext"]
# Kexts a macOS 26 build can carry that were never run on 27 and are not in the reference's macOS 27 set: the Wi-Fi
# stack that replaces Apple's Skywalk, the Intel Bluetooth patcher, the generic Super I/O sensor kext. Each stops at
# macOS 26 unless the PC's own config already gives it an upper limit. Chosen here, not read from the reference: the
# reference's own limits for some of them are lower (24.99.99) and would take them away from a PC's macOS 26.
TAHOE_ONLY = ["IOSkywalkFamily.kext", "IO80211FamilyLegacy.kext", "RTW89Bridge.kext", "RTW89Legacy.kext",
              "RTW89Wifi.kext", "IntelBTPatcher.kext", "SMCSuperIO.kext", "AirportItlwm.kext", "itlwm.kext",
              "AirportBrcmFixup.kext", "IntelBluetoothFirmware.kext", "IntelBluetoothInjector.kext",
              "BrcmPatchRAM3.kext", "BrcmFirmwareData.kext", "BrcmBluetoothInjector.kext"]
TAHOE_MAX = "26.99.99"
# Kexts of a PC's own macOS 26 build that may load on 27 as they are. The first group ran on the reference; the
# Ethernet drivers after it did not, and stay open because a 27 without a network cannot send its logs. Every other
# kext with code in it that the kit does not bring stops at macOS 26: an unknown kext on a new kernel is the likeliest
# reason for a start that hangs, and it then hangs with no log.
# Drivers that link against the macOS 27 kernel (checked with the import check) but that nobody has run
# there yet. They are kept ON: a laptop without its keyboard, trackpad and battery drivers cannot be used on macOS 27
# at all. The user can turn any of them off from macOS 26 (the drivers step), which is the way back into macOS 27
# when one of them stops it from starting.
TRY_27 = ["VoodooPS2Controller.kext", "VoodooPS2Keyboard.kext", "VoodooPS2Trackpad.kext", "VoodooPS2Mouse.kext",
          "VoodooInput.kext", "VoodooI2C.kext", "VoodooI2CServices.kext", "VoodooGPIO.kext", "VoodooI2CHID.kext",
          "VoodooI2CELAN.kext", "VoodooI2CSynaptics.kext", "VoodooI2CFTE.kext", "VoodooI2CAtmelMXT.kext",
          "SMCBatteryManager.kext", "SMCLightSensor.kext", "SMCDellSensors.kext",
          "BrightnessKeys.kext", "IntelSnowMausi.kext"]
# Not on any macOS 27 list, so it stops at macOS 26 with every other unknown kext: ECEnabler patches Apple's ACPI
# platform driver, and macOS 27 runs on the kit's own platform driver, so it has nothing to patch there.
# Drivers the kit holds at macOS 26 by default, that link on macOS 27 and that a user may turn on there to try. This list
# is the one kit/v3-kit.json carries (tests/test_may27_matches_repo.py keeps the two equal): input, Wi-Fi, Bluetooth, audio
# and AMD power drivers a 1401 machine already runs. None is on by default. AppleALC finds no AppleHDA on macOS 27 and
# stays inert unless a later build ships one; it is offered so a machine's own setup can still be tried as it is.
# WhateverGreen is not offered: macOS 27 has no Apple AMD or Intel graphics driver for it to patch.
MAY_27 = ["SMCSuperIO.kext", "VoodooPS2Controller.kext", "VoodooI2C.kext", "VoodooI2CHID.kext", "VoodooI2CELAN.kext",
          "VoodooI2CSynaptics.kext", "VoodooI2CFTE.kext", "VoodooI2CAtmelMXT.kext", "NVMeFix.kext", "AppleALC.kext",
          "AppleALCU.kext", "itlwm.kext", "IntelBluetoothFirmware.kext", "IntelBTPatcher.kext", "BlueToolFixup.kext",
          "BrcmPatchRAM2.kext", "BrcmPatchRAM3.kext", "BrcmFirmwareData.kext", "AMDRyzenCPUPowerManagement.kext"]
KNOWN_27 = ["Lilu.kext", "VirtualSMC.kext", "SMCProcessor.kext", "AppleMCEReporterDisabler.kext", "USBToolBox.kext",
            "RTL812xLucy.kext",
            "LucyRTL8125Ethernet.kext", "IntelMausi.kext", "IntelMausiEthernet.kext", "AppleIGC.kext", "AppleIGB.kext", "IntelLucy.kext",
            "RealtekRTL8111.kext", "AtherosE2200Ethernet.kext"]
# The parts of the identity tables that belong to one machine. They are blanked in the kit and filled from each PC's own
# config when the kit is applied.
PLATFORM_IDS = {"DataHub": ["SystemSerialNumber", "SystemUUID"],
                "PlatformNVRAM": ["MLB", "ROM", "SystemSerialNumber", "SystemUUID"],
                "SMBIOS": ["BoardSerialNumber", "ChassisSerialNumber", "SystemSerialNumber", "SystemUUID"]}
# A Kernel.Block entry that takes Apple's own kext away so an injected one can replace it must stop where the injected
# one stops, or macOS 27 is left with neither.
BLOCK_CAPS = ["com.apple.iokit.IOSkywalkFamily"]
PERSONALITY = [{"name": "VirtualSMC.kext", "from": "AppleACPIPlatformExpert", "to": "IOACPIPlatformExpert"}]
# Copied only when the reference has them; -v is required. Lilu and VirtualSMC refuse an unknown kernel without
# their beta switches.
# The second line was found missing on the first real upgrade: the reference starts macOS 27.2 with all of
# them, and every 27.2 start that reached the network had the live console (a2x_conlive=1) beside -v. The first four
# are read by the platform kexts the kit brings, the last two by the NVIDIA kernel driver.
BOOT_ARGS = ["-v", "-lilubetaall", "-vsmcbeta", "-no_compat_check",
             "a2x_conlive=1", "pci_log=0x201", "pci_log_mode=0x2", "gfxrst=4", "nvrmholdcap=180"]
SET = ["Misc/Security/SecureBootModel", "PlatformInfo/Generic/SystemProductName"]


# Bundle folders that can carry a bundle identifier.
BUNDLE_SUFFIXES = (".kext", ".bundle", ".framework", ".app", ".plugin", ".appex")
# Info.plist locations inside a bundle, in the order they are tried.
INFO_PATHS = ("Contents/Info.plist", "Info.plist", "Resources/Info.plist", "Versions/A/Resources/Info.plist")
VERSION_PATHS = ("Contents/version.plist", "version.plist", "Resources/version.plist")
# Only these keys of a version.plist are Apple's build stamps.
APPLE_VERSION_KEYS = ("BuildVersion", "SourceVersion")
# Components that are Apple's but are fetched from Apple on the user's machine at install time. The kit names them in
# its manifest and carries no copy, so a copy in the kit is still a hit. Filled by the fetch step.
FETCHED_FROM_APPLE = {}
# Apple-identified bundles that are our own rebuild: bundle identifier -> why. Empty on purpose.
OWN_REBUILD = {}

# Where each Apple item the Beta 7 kit carried comes from instead: the user's machine fetches it from Apple (the same
# catalog download p1401/fullinstaller.py already does for the macOS installer), and the kit holds a manifest row and no
# copy. "path" is where the item sat in the Beta 7 kit; "src" is Apple's product that carries it; "fallback" is what we
# write ourselves when Apple publishes no x86_64 copy. "proof" says what is still unchecked: nothing here has been run.
# sha256 of Apple's own DriverKit cache in the macOS 27.2 restore image 26B123; kit/system/driverkit/dsc-recipe.json is made for it
CACHE_BASE_SHA256 = "8a18186c0b098bc8351c9a47b5cda0ddc4f10938766af454a1419dc04ac454d7"

APPLE_ROUTES = {
    "AppleRTC.kext": {
        "path": "Kexts/AppleRTC.kext", "src": "the macOS 26 InstallAssistant from Apple's catalog (fullinstaller.latest(26)); 27's own binaries are arm64e only",
        "fallback": "NMXRTC.kext (NMX_OWN_RTC builds it into the kit)", "fallback_kext": "NMXRTC.kext",
        "proof": "MEASURED 12-02: the 26 installer carries AppleRTC.kext without its executable (Intel macOS 26 keeps kext code only in "
                 "the kernel collections), and the entry in Apple's BootKernelExtensions.kc is not relinkable (p1401/kc_fileset.py: 0 imports, "
                 "0 external relocations, 383 undefined symbols). So the kit carries NMXRTC and no AppleRTC fetch row",
        "unfetchable": True},
    "dyld_shared_cache_x86_64": {
        "path": "system/driverkit/dyld_shared_cache_x86_64",
        "src": "the macOS 27 restore image (IPSW), member 141-12278-173.dmg = BuildManifest Cryptex1,RosettaOS, file "
               "/System/DriverKit/System/Library/dyld/dyld_shared_cache_x86_64 (the Apple CDN image the lay-down already downloads)",
        "fallback": None,
        "proof": "MEASURED 12-02 on the mini for 26B123: Apple's cache sha256 8a18186c0b098bc8351c... is pinned in p1401/apple_fetch.py "
                 "(ITEMS pin_by_build). The Beta 7 kit's copy (e54e128a18f0...) is Apple's cache with 8 patched body bytes and our "
                 "re-signature: Apple code in our package. Beta 8: fetch, then apply the recipe (kit/system/driverkit/dsc-recipe.json, 8 libdyld vtable "
                 "displacement bytes, tools/build/dsc_patch.py) and re-sign with tools/build/dsc_sign.py (reproduces the kit's signature byte for "
                 "byte) on the user's machine; the kit ships only the recipe"},
    "auxkcload": {
        "path": "driver/payload/usr/libexec/auxkcload", "src": "the user's own macOS 26 or 27 system, /usr/libexec/auxkcload on the volume being installed to",
        "fallback": "a small loader of our own (rewrite)", "proof": "UNVERIFIED: that the user's x86_64 volume has it"},
    "*.delta": {
        "path": "laydown/*.delta", "src": "a recipe applied on the user's machine to the Apple kernel collection they downloaded",
        "fallback": None, "proof": "UNVERIFIED: the literal bytes of the six Beta 7 patches are unresolved without the base KDK"},
}


def _read_plist(bundle, names):
    for rel in names:
        path = os.path.join(bundle, rel)
        if os.path.isfile(path):
            with open(path, "rb") as fh:
                return plistlib.load(fh)
    return None


def _scan_bundle(bundle, rel, own):
    try:
        info = _read_plist(bundle, INFO_PATHS)
    except Exception:   # noqa: BLE001 - reported as a hit: a check that cannot run must not read as clean
        return {"path": rel, "identifier": "", "reason": "Info.plist cannot be read"}
    ident = (info or {}).get("CFBundleIdentifier") or ""
    if ident in own:
        return None
    if ident.startswith("com.apple."):
        return {"path": rel, "identifier": ident, "reason": "bundle identifier is Apple's"}
    try:
        ver = _read_plist(bundle, VERSION_PATHS)
    except Exception:   # noqa: BLE001
        return {"path": rel, "identifier": ident, "reason": "version.plist cannot be read"}
    stamp = [k for k in APPLE_VERSION_KEYS if k in (ver or {})]
    if stamp:
        return {"path": rel, "identifier": ident, "reason": "version.plist carries Apple's " + "/".join(stamp)}
    return None


# Material that is Apple's but is not inside a bundle with an Apple identifier.
MACHO_MAGICS = (b"\xcf\xfa\xed\xfe", b"\xce\xfa\xed\xfe", b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca")
# A bare "Apple Inc." is not a marker: our own tables list Apple's machines by that vendor name. Apple's own build
# stamp and copyright line are.
APPLE_MARKERS = (re.compile(rb"@\(#\)PROGRAM:"), re.compile(rb"Copyright[^\n\x00]{0,60}Apple Inc"),
                 re.compile(rb"Apple Inc\. All rights reserved"))
CODE_DIRECTORY = b"\xfa\xde\x0c\x02"


def _signing_identifier(body):
    """The identifier in the first code directory of a Mach-O's signature, or ""."""
    i = body.rfind(CODE_DIRECTORY)
    if i < 0 or i + 24 > len(body):
        return ""
    ident_off = int.from_bytes(body[i + 20:i + 24], "big")
    end = body.find(b"\x00", i + ident_off, i + ident_off + 256)
    return body[i + ident_off:end].decode("ascii", "replace") if end > 0 else ""
DYLD_CACHE_MAGIC = b"dyld_v1"
MAX_MACHO = 512 * 1024 * 1024
# Patch files whose base is Apple's: "<path relative to the kit>": why it is ours. Each entry was measured against the
# exact base the installer applies it to (docs/apple-binaries-census.md, "Patch files cleared").
_KC_UPDATE = ("literal bytes land in the sandbox kext's __text and __cstring and equal our own Sandbox build byte for "
              "byte, except 4-byte link-time fields that are zero in the unlinked build; the rest is __LINKEDIT link data")
_SPOTLIGHT = ("9 records against the Beta 7 boot collection: our own Sandbox stand-in code (b8/sandbox-bulk cave.s, the "
              "sb_check_bulk fix) in the stand-in's unused text tail, and 4-byte rel32 displacements to reach it; no Apple bytes")
OWN_DELTAS = {
    "driver/kc/boot-update.delta": "3,501 literal bytes: " + _KC_UPDATE,
    "driver/kc/boot-from-b3.delta": "3,743 literal bytes: " + _KC_UPDATE,
    "driver/kc/boot-spotlight.delta": _SPOTLIGHT,
    "driver_apple/boot-spotlight.delta": _SPOTLIGHT,
    "laydown/boot-spotlight.delta": _SPOTLIGHT,
    "driver/kc/system-update.delta": "0 literal bytes: every byte it makes comes from the user's own collection",
    "driver/kc/system-from-b3.delta": "0 literal bytes: every byte it makes comes from the user's own collection",
    "laydown/boot-26B123.delta": "literals are link metadata, relocated pointers proven from the collection's own fixups, "
                                 "and our own sandbox and A2XAMFIEarly builds; no Apple code (census verdict)",
    "laydown/sys-26B123.delta": "literals are link metadata and relocated pointers proven from the collection's own "
                                "fixups; no Apple code (census verdict)",
}


MACHO_X86_64 = b"\xcf\xfa\xed\xfe\x07\x00\x00\x01"


def read_delta(data):
    """(new size, diff block, literal block) of a bsdiff patch, or None when it is not one."""
    import bz2  # noqa: PLC0415
    import struct  # noqa: PLC0415
    if data[:8] != b"BSDIFF40":
        return None
    cl, dl, new = struct.unpack("<qqq", data[8:32])
    return new, bz2.decompress(data[32 + cl:32 + cl + dl]), bz2.decompress(data[32 + cl + dl:])


def literal_apple_evidence(extra):
    """What in a patch's literal bytes is Apple's own code: an x86-64 Mach-O header, Apple's build stamp, or a code
    signature naming a com.apple.* identifier. Apple identifiers as plain text are not counted: a kernel collection's
    link data lists the kexts it holds by identifier."""
    found = []
    n = extra.count(MACHO_X86_64)
    if n:
        found.append(f"{n} x86-64 Mach-O header(s)")
    if b"@(#)PROGRAM:" in extra:
        found.append("Apple build stamp")
    if _signing_identifier(extra).startswith("com.apple."):
        found.append("code signature with an Apple identifier")
    return found


def _delta_note(path):
    """What a bsdiff patch carries: its literal bytes (new data stored as it is) and how many bytes of the Apple base it
    changes. Everything else in the new file comes from the base, which the user's machine supplies. Returns
    (text, apple evidence list)."""
    with open(path, "rb") as fh:
        parts = read_delta(fh.read())
    if parts is None:
        return "not a bsdiff patch; read as unknown", []
    new, diff, extra = parts
    n = len(extra) or 1
    zero = sum(1 for b in extra if b == 0)
    evidence = literal_apple_evidence(extra)
    text = (f"bsdiff patch of an Apple file: makes {new} bytes, {sum(1 for b in diff if b)} of them changed from the base, "
            f"{len(extra)} literal bytes ({100 * zero // n}% zero); "
            + ("Apple code in the literals: " + ", ".join(evidence) if evidence else
               "no Mach-O header, Apple build stamp or Apple code signature in the literals"))
    return text, evidence


def _scan_file(path, rel, own_deltas):
    name = os.path.basename(path)
    try:
        if name.startswith("dyld_shared_cache"):
            return {"path": rel, "identifier": "", "reason": "Apple dyld shared cache"}
        if name.endswith(".delta") and rel not in own_deltas:
            text, evidence = _delta_note(path)
            return {"path": rel, "identifier": "", "reason": text, "kind": "apple" if evidence else "delta"}
        if os.path.islink(path) or os.path.getsize(path) < 8:
            return None
        with open(path, "rb") as fh:
            head = fh.read(8)
            if head[:7] == DYLD_CACHE_MAGIC:
                return {"path": rel, "identifier": "", "reason": "Apple dyld shared cache"}
            if head[:4] not in MACHO_MAGICS or os.path.getsize(path) > MAX_MACHO:
                return None
            body = head + fh.read()
        sign = _signing_identifier(body)
        if sign.startswith("com.apple."):
            return {"path": rel, "identifier": sign, "reason": "Mach-O is signed with Apple's identifier"}
        found = [m.pattern.decode() for m in APPLE_MARKERS if m.search(body)]
        if found:
            return {"path": rel, "identifier": "", "reason": "Mach-O carries Apple's build marker " + ", ".join(found)}
    except Exception as error:   # noqa: BLE001 - a file that cannot be read must not read as clean
        return {"path": rel, "identifier": "", "reason": f"cannot be read ({error})"}
    return None


def apple_code_scan(root, own=None, own_deltas=None):
    """Returns the Apple bundles at or under root: [{"path", "identifier", "reason"}]. A bundle is Apple's when its
    CFBundleIdentifier starts com.apple. or its version.plist carries Apple's BuildVersion or SourceVersion. An
    identifier listed in own (default OWN_REBUILD) is our own rebuild and is not a hit."""
    own = OWN_REBUILD if own is None else own
    own_deltas = OWN_DELTAS if own_deltas is None else own_deltas
    hits = []
    root = os.path.normpath(root)
    if os.path.isfile(root):
        h = _scan_file(root, os.path.basename(root), own_deltas)
        return [h] if h else []
    if root.endswith(BUNDLE_SUFFIXES):
        h = _scan_bundle(root, os.path.basename(root), own)
        if h:
            hits.append(h)
    for here, dirs, files in os.walk(root):
        for d in dirs:
            if d.endswith(BUNDLE_SUFFIXES):
                bundle = os.path.join(here, d)
                h = _scan_bundle(bundle, os.path.relpath(bundle, root), own)
                if h:
                    hits.append(h)
        for f in files:
            full = os.path.join(here, f)
            h = _scan_file(full, os.path.relpath(full, root), own_deltas)
            if h:
                hits.append(h)
    return hits


def hard_hits(hits):
    """The hits that are Apple's own files. A patch file (kind "delta") holds a recipe against an Apple base that the
    user's machine supplies; it is reported by the gate but does not stop make or package on its own."""
    return [h for h in hits if h.get("kind") != "delta"]


def route_key(hit):
    """The APPLE_ROUTES key a hit belongs to, or None when the kit ships an Apple item with no listed route."""
    base = os.path.basename(hit["path"])
    if base.endswith(".delta"):
        return "*.delta"
    if base in APPLE_ROUTES:
        return base
    return next((k for k in APPLE_ROUTES if k.endswith(".kext") and k in hit["path"].split("/")), None)


def unrouted(hits):
    """The hits with no route listed: Apple code the kit carries and nothing says where it comes from instead."""
    return [h for h in hits if route_key(h) is None]


def route_note(hits):
    """For each hit that is one of the Apple items the Beta 7 kit carried, where it comes from instead."""
    notes = []
    for h in hits:
        base = os.path.basename(h["path"])
        key = "*.delta" if base.endswith(".delta") else base if base in APPLE_ROUTES else next(
            (k for k in APPLE_ROUTES if k.endswith(".kext") and k in h["path"].split("/")), None)
        if key and key not in notes:
            notes.append(key)
    return "".join(f" | {k}: fetch from {APPLE_ROUTES[k]['src']}" for k in notes)


def routes_main():
    """Prints where every Apple item the kit used to carry now comes from."""
    for k, r in APPLE_ROUTES.items():
        print(f"{k}\n  was: {r['path']}\n  from: {r['src']}\n  fallback: {r['fallback'] or 'none'}\n  {r['proof']}")
    return 0


def describe_hits(hits):
    return "; ".join(f"{h['path']} ({h['identifier'] or '?'}: {h['reason']})" for h in hits)


KEPT = os.path.join(HERE, "kit", "kept-components.json")


def manifest_names(manifest):
    """Every kext a kit manifest names, by any key."""
    names = {k["name"] for k in manifest.get("kexts") or []}
    names |= {k["name"] for k in manifest.get("apple_fetch") or []}   # fetched from Apple: still a named component
    names |= {c["name"] for c in manifest.get("caps") or []}
    for key in ("known_27", "known_27_mac", "try_27", "may_27", "gfx_27"):
        names |= set(manifest.get(key) or [])
    names |= {p["name"] for p in manifest.get("personality") or []}
    return names


def check_kept(manifest, kept_path=KEPT):
    """Returns the kept components a kit manifest has dropped without a proof line. kept-components.json holds
    "kept" (names) and "replaced" (name -> the line that proves its replacement on the same machine). A name with a
    proof line may leave the manifest; it then stays a fallback choice, not a deletion."""
    with open(kept_path) as fh:
        kept = json.load(fh)
    have = manifest_names(manifest)
    proofs = kept.get("replaced") or {}
    return sorted(n for n in kept["kept"] if n not in have and not str(proofs.get(n, "")).strip())


def _entries(cfg):
    return {e["BundlePath"].split("/")[-1]: e for e in cfg["Kernel"]["Add"] if e.get("Enabled")}


OWN_RTC_REPLACES = "AppleRTC.kext"


# build.sh <dir> writes <dir>/NMXRTC.kext; this is the conventional output folder next to its source
DEFAULT_OWN_RTC = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "realmac27", "kext", "NMXRTC", "out", "NMXRTC.kext")
DEFAULT_OWN_CPUPM = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "realmac27", "kext", "A2XCPUPM", "out", "A2XCPUPM.kext")
BUILD_RTC_HELP = ("bash realmac27/kext/NMXRTC/build.sh <folder>, then NMX_OWN_RTC=<folder>/NMXRTC.kext (or build into "
                  "realmac27/kext/NMXRTC/out so it is found by itself)")


def own_rtc_kext():
    """Folder of a built NMXRTC.kext: NMX_OWN_RTC if set, else the conventional build output if it exists, else None. NMXRTC is the
    default RTC of a kit: Apple's AppleRTC cannot be carried (Apple code) and cannot be fetched (on Intel macOS 26 its code
    exists only inside the kernel collections and the entry is not relinkable, p1401/kc_fileset.py)."""
    path = os.environ.get("NMX_OWN_RTC", "")
    if not path:
        # NMX_OWN_RTC_DEFAULT_DIR replaces the conventional folder (set and empty means none): the tests pin it to an empty folder so a
        # kext built into a real checkout cannot reach into a test kit
        default = os.environ.get("NMX_OWN_RTC_DEFAULT_DIR")
        default = DEFAULT_OWN_RTC if default is None else default
        built = default and os.path.isfile(os.path.join(default, "Contents", "MacOS", "NMXRTC")) \
            and os.path.isfile(os.path.join(default, "Contents", "Info.plist"))
        return default if built else None
    if not os.path.isfile(os.path.join(path, "Contents", "MacOS", "NMXRTC")) or not os.path.isfile(os.path.join(path, "Contents", "Info.plist")):
        sys.exit(f"NMX_OWN_RTC={path} is not a built NMXRTC.kext (needs Contents/MacOS/NMXRTC and Contents/Info.plist)")
    hits = hard_hits(apple_code_scan(path))
    if hits:
        sys.exit(f"NMX_OWN_RTC={path} holds Apple code: {describe_hits(hits)}")
    return path


def own_cpupm_kext():
    """Folder of a built A2XCPUPM.kext (our CPU speed driver for Intel Macs on macOS 27): NMX_OWN_CPUPM if set, else the
    conventional build output if it exists, else None. It is ours, not in any reference config (a PC's config has no CPU
    driver), so like NMXRTC it is carried from its build. It stands aside on AMD, Hardware P-states, XCPM and Apple's own
    CPU driver, so it is listed for every machine."""
    default = os.environ.get("NMX_OWN_CPUPM_DEFAULT_DIR")   # set and empty means none (tests)
    path = os.environ.get("NMX_OWN_CPUPM") or (DEFAULT_OWN_CPUPM if default is None else default)
    if not path or not os.path.isfile(os.path.join(path, "Contents", "MacOS", "a2x_cpupm")):
        if os.environ.get("NMX_OWN_CPUPM"):
            sys.exit(f"NMX_OWN_CPUPM={path} is not a built A2XCPUPM.kext (needs Contents/MacOS/a2x_cpupm)")
        return None
    hits = hard_hits(apple_code_scan(path))
    if hits:
        sys.exit(f"{path} holds Apple code: {describe_hits(hits)}")
    return path


def make(config, kexts, out):
    with open(config, "rb") as fh:
        cfg = plistlib.load(fh)
    have = _entries(cfg)
    if os.path.exists(out) and os.listdir(out):
        sys.exit(f"refusing to write into the nonempty folder {out}")
    # Every bundle the kit will take must be here before anything is written, so a refusal leaves no half kit.
    missing = [n for s in SPEC for n in (s.get("names") or [s["name"]]) if n in have and not os.path.isdir(os.path.join(kexts, n))]
    if missing:
        sys.exit(f"enabled in the reference config but not in {kexts}: {missing}; copy them from the same EFI")
    # Apple's own code is never put in a kit. Every bundle the kit would take is scanned before anything is written.
    own_rtc = own_rtc_kext()
    if own_rtc is None and OWN_RTC_REPLACES in have:
        # not fatal: a kit may be made for tests and for other machines. But this kit has no RTC that works on Intel macOS 26.
        print(f"WARNING: the reference enables {OWN_RTC_REPLACES}, which a kit can neither carry (Apple code) nor fetch (not relinkable "
              f"out of Apple's kernel collection). This kit has no RTC kext. Build ours first: {BUILD_RTC_HELP}")
    for s in SPEC:
        n = next((n for n in (s.get("names") or [s["name"]]) if n in have), None)
        if n is None or (own_rtc and n == OWN_RTC_REPLACES):
            continue
        if n in FETCHED_FROM_APPLE:
            sys.exit(f"{n} is fetched from Apple at install time and must not be copied into the kit")
        hits = hard_hits(apple_code_scan(os.path.join(kexts, n)))
        if hits and n in APPLE_ROUTES:
            continue   # Apple's copy is not carried: the manifest gets an apple_fetch row below
        if hits:
            sys.exit(f"{n} in the reference is Apple's, and Apple code is downloaded from Apple on the user's machine, "
                     f"never shipped, so no kit is made: {describe_hits(hits)}")
    os.makedirs(os.path.join(out, "Kexts"), exist_ok=True)
    # source_config is the file's name only: a kit is handed to other people and must not carry a path (a user name, a
    # folder layout) from the machine that made it.
    manifest = {"kit": "nullmoth-v3-macos27", "darwin": v3_macos27.DARWIN, "source_config": os.path.basename(config),
                "kexts": [], "caps": [], "personality": [], "boot_args": [], "set": {}}
    # Apple's DriverKit dyld cache is never carried (Apple code): the manifest names it, with the pin of Apple's file and the
    # recipe that turns it into what the kit needs. The recipe ships in the system package (kit/system/driverkit).
    cache_route = APPLE_ROUTES["dyld_shared_cache_x86_64"]
    manifest.setdefault("apple_fetch", []).append({
        "name": "dyld_shared_cache_x86_64", "kind": "file", "from": "apple", "src": cache_route["src"], "fallback": None,
        "sha256": CACHE_BASE_SHA256, "recipe": "system/driverkit/dsc-recipe.json"})
    for s in SPEC:
        names = s.get("names") or [s["name"]]
        name = next((n for n in names if n in have), None)
        if own_rtc and name == OWN_RTC_REPLACES:
            continue   # NMXRTC replaces it (carried below); there is no fetch row because Apple's copy cannot be used on Intel
        if name in APPLE_ROUTES and hard_hits(apple_code_scan(os.path.join(kexts, name))):
            e = have[name]
            route = APPLE_ROUTES[name]
            manifest.setdefault("apple_fetch", []).append({
                "name": name, "from": "apple", "src": route["src"], "fallback": route["fallback"], "sha256": None,
                "fallback_kext": route.get("fallback_kext"),
                "executable": e.get("ExecutablePath", ""), "min_kernel": e.get("MinKernel", ""), "max_kernel": e.get("MaxKernel", ""),
                "when": s["when"], "position": s["position"]})
            continue   # the kit holds a row, never Apple's file
        if name is None:
            if s.get("optional"):
                continue
            if own_rtc and OWN_RTC_REPLACES in names:
                continue   # a reference that already starts 27 with NMXRTC (the test PC) has no AppleRTC row to replace
            if s["when"] == "always":
                sys.exit(f"the reference config has none of {names} enabled; it is not a macOS 27 config")
            continue
        e = have[name]
        shutil.copytree(os.path.join(kexts, name), os.path.join(out, "Kexts", name), symlinks=True)
        k = {"name": name, "when": s["when"], "position": s["position"], "executable": e.get("ExecutablePath", ""),
             "min_kernel": e.get("MinKernel", ""), "max_kernel": e.get("MaxKernel", "")}
        for key in ("section", "ids", "needs_lilu"):
            if key in s:
                k[key] = s[key]
        manifest["kexts"].append(k)
    own_cpupm = own_cpupm_kext()
    if own_cpupm:
        shutil.copytree(own_cpupm, os.path.join(out, "Kexts", "A2XCPUPM.kext"), symlinks=True)
        manifest["kexts"].append({"name": "A2XCPUPM.kext", "when": "always", "position": "end",
                                  "executable": "Contents/MacOS/a2x_cpupm", "min_kernel": "27.0.0", "max_kernel": ""})
    else:
        print("WARNING: no built A2XCPUPM.kext (NMX_OWN_CPUPM); this kit has no CPU speed driver for Intel Macs on 27")
    if own_rtc:
        shutil.copytree(own_rtc, os.path.join(out, "Kexts", "NMXRTC.kext"), symlinks=True)
        manifest["kexts"].append({"name": "NMXRTC.kext", "when": "always", "position": "end",
                                  "executable": "Contents/MacOS/NMXRTC", "min_kernel": "27.0.0", "max_kernel": ""})
    for c in CAPS:
        if c in have and have[c].get("MaxKernel"):
            manifest["caps"].append({"name": c, "max_kernel": have[c]["MaxKernel"]})
    capped = {c["name"] for c in manifest["caps"]}
    manifest["caps"] += [{"name": n, "max_kernel": TAHOE_MAX} for n in TAHOE_ONLY if n not in capped]
    manifest["block_caps"] = [{"identifier": i, "max_kernel": TAHOE_MAX} for i in BLOCK_CAPS]
    manifest["known_27"] = list(KNOWN_27)
    manifest["try_27"] = list(TRY_27)
    manifest["may_27"] = list(MAY_27)
    # Kernel patches of a PC's own config that may be carried to macOS 27, and ours that stand in for one that may not:
    # tools/build/kernel_patches_27.py check wrote the file from the macOS 26 and 27 kernels. A kit without the file carries
    # none, which is what every kit did before.
    plist27 = os.path.join(os.path.dirname(os.path.abspath(__file__)), "patches_27.json")
    if os.path.exists(plist27):
        with open(plist27) as fh:
            p27 = json.load(fh)
        manifest["patches_27"] = [r["mark"] for r in p27["carried"]]
        # The patches this checker looked at and ruled out, with the reason. Golden Gate must not treat one of these as
        # an unknown patch: it is a decision of ours, and on an AMD processor an unknown patch stops the staging.
        manifest["patches_27_left"] = [{"mark": r["mark"], "why": r.get("why", "")} for r in p27.get("left", []) if r.get("mark")]
        manifest["patches_27_own"] = p27["own"]
        manifest["patches_27_kernel_sha256"] = p27["kernel_27_sha256"]
    nv = cfg["NVRAM"]["Add"].get("7C436110-AB2A-4BBB-A880-FE41995C9F82", {})
    if isinstance(nv.get("csr-active-config"), bytes) and len(nv["csr-active-config"]) == 4:
        manifest["csr_active_config"] = nv["csr-active-config"].hex()
    pi = cfg.get("PlatformInfo") or {}
    if pi.get("Automatic") is False and all(isinstance(pi.get(s), dict) for s in PLATFORM_IDS):
        tables = {}
        for sect, ids in PLATFORM_IDS.items():
            tables[sect] = dict(pi[sect])
            for key in ids:
                if key in tables[sect]:
                    tables[sect][key] = b"" if isinstance(tables[sect][key], bytes) else ""
        with open(os.path.join(out, v3_macos27.PLATFORM), "wb") as fh:
            plistlib.dump(tables, fh)
        manifest["platform"] = v3_macos27.PLATFORM
    # System kexts the reference pulls into the boot collection for macOS 27 so that the injected driver can link.
    manifest["force"] = [
        {"bundle_path": f["BundlePath"], "identifier": f["Identifier"], "executable": f.get("ExecutablePath", ""),
         "plist_path": f.get("PlistPath", "Contents/Info.plist"), "min_kernel": f.get("MinKernel", ""),
         "max_kernel": f.get("MaxKernel", "")}
        for f in (cfg["Kernel"].get("Force") or []) if f.get("Enabled") and f.get("MinKernel")]
    for p in PERSONALITY:
        info = os.path.join(kexts, p["name"], "Contents", "Info.plist")
        with open(info, "rb") as fh:
            pers = plistlib.load(fh).get("IOKitPersonalities") or {}
        if any(isinstance(v, dict) and v.get("IOProviderClass") == p["to"] for v in pers.values()):
            manifest["personality"].append(p)
    args = (cfg["NVRAM"]["Add"].get("7C436110-AB2A-4BBB-A880-FE41995C9F82", {}).get("boot-args") or "").split()
    manifest["boot_args"] = [a for a in BOOT_ARGS if a in args]
    for dotted in SET:
        v = v3_macos27._get_path(cfg, dotted)
        if v is not None:
            manifest["set"][dotted] = v
    # The cards macOS 27 is offered for: the ones this repository records as tried, written into the kit so that the
    # kit says what it has run on. Nothing about the reference machine's own card is read here.
    from p1401 import nullmoth  # noqa: PLC0415
    manifest["gpu_ids"] = sorted(str(i).upper() for i in nullmoth.TABLE["tested"])
    with open(os.path.join(out, v3_macos27.MANIFEST), "w") as fh:
        json.dump(manifest, fh, indent=1, sort_keys=True)
    kit = v3_macos27.load_kit(out)   # the kit must pass the same checks a build applies
    print(f"kit {out}: {[k['name'] for k in kit['kexts']]}, boot-args {kit['boot_args']}, "
          f"personality {[p['name'] for p in kit['personality']]}, caps {[c['name'] for c in kit['caps']]}")
    return kit


# The built-in AMD/Intel graphics path ("test"). Golden Gate stages a PC by the graphics it starts on: an NVIDIA card the
# driver takes stages "nvidia", built-in AMD or Intel graphics with no such card stages "test" and runs the driver_test
# package instead of the driver one. On "test" the NVIDIA kernel driver and its boot arguments are left out (only.nvidia)
# and the AMD/Intel driver is asked to take the screen (level 3: on a PC whose only GPU lights the console, the lower
# levels leave the GPU to the firmware); on "nvidia" those two arguments are left out (only.test).
TEST_BOOT_ARGS = ["nmxintel=3", "nmxamd=3"]
NVIDIA_ONLY = ["NVRM.kext", "gfxrst=4", "nvrmholdcap=180"]


def _graphics_test(manifest):
    paths = [p for p in (manifest.get("graphics") or ["nvidia"]) if p != "test"]
    manifest["graphics"] = paths + ["test"]
    manifest["boot_args"] = list(manifest.get("boot_args") or []) + [a for a in TEST_BOOT_ARGS
                                                                     if a not in (manifest.get("boot_args") or [])]
    manifest["only"] = dict(manifest.get("only") or {})
    manifest["only"]["test"] = list(TEST_BOOT_ARGS)
    have = {k["name"] for k in manifest.get("kexts") or []} | set(manifest.get("boot_args") or [])
    manifest["only"]["nvidia"] = sorted(set(manifest["only"].get("nvidia") or []) | {n for n in NVIDIA_ONLY if n in have})


def package(kit_path, key, folder, installer):
    """Copies folder into the kit as <key> and names it in the manifest. Refuses, leaving the kit as it was, unless the
    kit loads, the installer is a file directly in the folder, and the kit does not already carry that package."""
    from p1401 import golden_gate  # noqa: PLC0415
    if key not in ("system", "driver", "driver_test", "laydown"):
        sys.exit(f"the package is system, driver, driver_test or laydown, not {key!r}")
    kit = v3_macos27.load_kit(kit_path)
    if os.sep in installer or installer.startswith(".") or not os.path.isfile(os.path.join(folder, installer)):
        sys.exit(f"{installer!r} is not a file directly in {folder}")
    link = golden_gate.outside_symlink(folder)
    if link:
        sys.exit(f"{folder} holds a symbolic link that names something outside it ({link}); a kit package may not")
    hits = hard_hits(apple_code_scan(folder))
    if hits:
        sys.exit(f"{folder} holds Apple code, which is never shipped: {describe_hits(hits)}{route_note(hits)}")
    dst = os.path.join(kit_path, key)
    if os.path.lexists(dst) or key in kit:
        sys.exit(f"the kit at {kit_path} already carries a {key} package; make the kit again to replace it")
    shutil.copytree(folder, dst, symlinks=True)
    mpath = os.path.join(kit_path, v3_macos27.MANIFEST)
    with open(mpath) as fh:
        manifest = json.load(fh)
    manifest[key] = {"dir": key, "installer": installer}
    if key == "driver_test":
        _graphics_test(manifest)
    tmp = mpath + ".tmp"
    with open(tmp, "w") as fh:
        json.dump(manifest, fh, indent=1, sort_keys=True)
    os.replace(tmp, mpath)
    kit = v3_macos27.load_kit(kit_path)
    kit["_path"] = kit_path
    src, why = golden_gate._package_source(kit, key)
    if not src:
        sys.exit(why)
    print(f"kit {kit_path}: {key} package {key}/{installer}")
    return kit


def diff(efi, config, kexts, kit_path):
    kit = v3_macos27.load_kit(kit_path)
    with open(os.path.join(efi, "EFI", "OC", "config.plist"), "rb") as fh:
        cfg = plistlib.load(fh)
    with open(config, "rb") as fh:
        ref = plistlib.load(fh)
    d = v3_macos27.diff_reference(cfg, ref, kit, os.path.join(efi, "EFI", "OC", "Kexts"), kexts)
    for line in d:
        print("DIFF", line)
    print(f"{len(d)} difference(s)")
    return d


def scan_main(folders):
    """The release gate: returns how many Apple bundles (or unreadable folders) were found."""
    bad = 0
    for f in folders:
        if not os.path.isdir(f):
            print(f"SCAN {f}: not a folder; nothing was checked")
            bad += 1
            continue
        hits = apple_code_scan(f)
        for h in hits:
            print(f"APPLE {f}: {h['path']} {h['identifier']} ({h['reason']})")
        bad += len(hits)
    print(f"{bad} Apple bundle(s) in {len(folders)} folder(s)")
    return bad


def kept_main(path):
    with open(path) as fh:
        manifest = json.load(fh)
    gone = check_kept(manifest)
    for n in gone:
        print(f"KEPT {n}: in the kept list, missing from {path}, no proof line")
    print(f"{len(gone)} kept component(s) dropped without proof")
    return len(gone)


if __name__ == "__main__":
    if len(sys.argv) == 5 and sys.argv[1] == "make":
        make(*sys.argv[2:])
    elif len(sys.argv) == 6 and sys.argv[1] == "package":
        package(*sys.argv[2:])
    elif len(sys.argv) >= 3 and sys.argv[1] == "scan":
        sys.exit(1 if scan_main(sys.argv[2:]) else 0)
    elif len(sys.argv) == 2 and sys.argv[1] == "routes":
        sys.exit(routes_main())
    elif len(sys.argv) == 3 and sys.argv[1] == "kept":
        sys.exit(1 if kept_main(sys.argv[2]) else 0)
    elif len(sys.argv) == 6 and sys.argv[1] == "diff":
        sys.exit(1 if diff(*sys.argv[2:]) else 0)
    else:
        sys.exit(__doc__)
