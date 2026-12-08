"""Check (and optionally fix) an OpenCore EFI that 1401 did not build - one a user assembled by hand or with another tool.

python -m p1401.efidoctor <EFI parent folder or stick root> [--report Report.json] [--boot-log opencore-*.txt ...] [--fix]

The same rules 1401 applies to its own builds, run against someone else's config:
  - files: every kext, SSDT, driver and tool the config names exists, Lilu loads first (validate.invariants)
  - kext order: Lilu before its plugins, VirtualSMC before its SMC plugins
  - NullMoth driver: when the PC has a supported NVIDIA card (from Report.json) or the config already carries the
    driver's boot-args, the tested boot-args, SIP value and installer BAR setting are present
  - laptops: the NVIDIA GPU's PCI path keeps acpi-wake-type = 1 (nullmoth.laptop_gpu_awake)
  - a failed boot's own log: bootfix.py
  - NullMoth's own drivers for this PC (with Report.json): the experimental GPU drivers for its card (own_gpu.py) and
    the other experimental drivers that fit (own_experimental.py), placed switched off exactly as in a 1401 build.
    --macos <Darwin major or macOS version> says which macOS the EFI is for (GPU drivers built for Tahoe skip 15).
--fix writes the corrections to config.plist after keeping config.plist.1401-backup-<time>; without it nothing is
written. Prints one line per finding and a JSON summary on the last line.
"""
import json
import os
import plistlib
import shutil
import sys
import time
from types import SimpleNamespace

from . import bootfix, identity_ready, mirror, nullmoth, own_experimental, own_gpu, validate

SMC_PLUGINS = {"SMCProcessor.kext", "SMCSuperIO.kext", "SMCBatteryManager.kext", "SMCLightSensor.kext", "SMCDellSensors.kext",
               "SMCRadeonGPU.kext", "SMCAMDProcessor.kext"}


def find_oc(root):
    for cand in (os.path.join(root, "EFI", "OC", "config.plist"), os.path.join(root, "OC", "config.plist"),
                 os.path.join(root, "config.plist")):
        if os.path.isfile(cand):
            return cand
    return None


def order_problems(cfg):
    names = [k.get("BundlePath", "").split("/")[-1] for k in cfg.get("Kernel", {}).get("Add", []) if k.get("Enabled")]
    out = []

    def first(n):
        return names.index(n) if n in names else None
    lilu, smc = first("Lilu.kext"), first("VirtualSMC.kext")
    for i, n in enumerate(names):
        if lilu is not None and n in validate.LILU_PLUGINS and i < lilu:
            out.append(f"{n} loads before Lilu.kext (Lilu must be first)")
        if smc is not None and n in SMC_PLUGINS and i < smc:
            out.append(f"{n} loads before VirtualSMC.kext")
    return out


def reorder(cfg):
    """Stable move of Lilu, then VirtualSMC, to the front of Kernel > Add; everything else keeps its order."""
    add = cfg.get("Kernel", {}).get("Add", [])
    rank = {"Lilu.kext": 0, "VirtualSMC.kext": 1}
    cfg["Kernel"]["Add"] = sorted(add, key=lambda k: rank.get(k.get("BundlePath", "").split("/")[-1], 2))


# Intel models Apple's macOS 15 / macOS 26 installers accept (boot.efi refuses any other with "This version of Mac OS X
# is not supported on this platform!" - stick logs: Mac-7BA5B2D9E42DDD94 = iMacPro1,1 on 26, Mac-F42386C8 on 15).
SEQUOIA_MODELS = {"iMac19,1", "iMac19,2", "iMac20,1", "iMac20,2", "iMacPro1,1", "MacPro7,1", "Macmini8,1", "MacBookAir9,1",
                  "MacBookPro15,1", "MacBookPro15,2", "MacBookPro15,3", "MacBookPro15,4", "MacBookPro16,1", "MacBookPro16,2",
                  "MacBookPro16,3", "MacBookPro16,4"}
TAHOE_MODELS = {"iMac20,1", "iMac20,2", "MacPro7,1", "MacBookPro16,1", "MacBookPro16,2", "MacBookPro16,4"}


def smbios_problems(cfg):
    """The SMBIOS model against what Apple's installers accept: a problem for macOS 15, a note for macOS 26."""
    model = ((cfg.get("PlatformInfo") or {}).get("Generic") or {}).get("SystemProductName") or ""
    if not model:
        return []
    if model not in SEQUOIA_MODELS:
        return [f"SMBIOS {model} is not a Mac that macOS 15 installs on: macOS stops with 'not supported on this platform'. "
                "Use MacPro7,1 (desktop with a graphics card), iMac20,1 (desktop on its iGPU) or MacBookPro16,2 (laptop)."]
    if model not in TAHOE_MODELS:
        return [f"note: SMBIOS {model} runs macOS 15 but not macOS 26; move to MacPro7,1, iMac20,1 or MacBookPro16,2 before "
                "updating to macOS 26 (new serial numbers with it)."]
    return []


def check(root, report=None, boot_logs=(), fix=False, stopped_at="", macos=None):
    cfg_path = find_oc(root)
    if not cfg_path:
        return {"ok": False, "problems": ["no EFI/OC/config.plist under " + root], "would_fix": [], "written": None}
    efi_parent = os.path.dirname(os.path.dirname(os.path.dirname(cfg_path)))
    with open(cfg_path, "rb") as fh:
        cfg = plistlib.load(fh)
    problems, fixes = [], []   # problems: only the user can fix (missing files); fixes: --fix writes them
    try:
        problems += validate.invariants(efi_parent)
    except Exception as error:  # a malformed config still gets the other checks
        problems.append(f"file check could not run: {type(error).__name__}: {error}")
    # notes, not problems: 1401 also plans older macOS for older PCs (macOS 12 on a MacBookPro13,1), where they do not apply
    notes = smbios_problems(cfg)
    notes += ["Apple ID: " + t for t in identity_ready.format_findings(identity_ready.check(cfg))]
    order = order_problems(cfg)
    if order:   # the order is a fix, not a problem: drop validate's own wording of it
        problems = [x for x in problems if "before Lilu" not in x]
    hw = {}
    if report:
        with open(report, encoding="utf-8") as fh:
            hw = json.load(fh)
        nullmoth.mark(hw)

    def change(rule, before, after, why):
        fixes.append(f"{rule}: {before or '(unset)'} -> {after} ({why})")

    target = cfg if fix else _plist_copy(cfg)
    result = SimpleNamespace(hardware=hw, disabled_devices={})
    generic = (target.get("PlatformInfo") or {}).get("Generic") or {}
    rom = identity_ready.rom_bytes(generic.get("ROM"))
    if rom is not None and len(rom) == 6 and not identity_ready.is_unicast(rom):
        change("rom-unicast", rom.hex().upper(), identity_ready.unicast_rom(rom).hex().upper(),
               "a multicast value is not a valid network address; this changes the Mac Apple's services see")
        generic["ROM"] = identity_ready.unicast_rom(rom)
    nv_args = ((target.get("NVRAM", {}).get("Add", {}).get("7C436110-AB2A-4BBB-A880-FE41995C9F82", {}) or {}).get("boot-args") or "")
    if hw and nullmoth.cards(hw):
        target.setdefault("NVRAM", {}).setdefault("Add", {})
        target.setdefault("DeviceProperties", {}).setdefault("Add", {})
        if nullmoth.apply(target, result, change):
            q = target.setdefault("Booter", {}).setdefault("Quirks", {})
            # The Mac app sets the full-size window after the driver is installed (ResizeAppleGpuBars -1 and an explicit
            # UEFI ResizeGpuBars size). Forcing the installer's 0 back on a later repair makes every start the slow small-BAR one.
            uq = (target.get("UEFI") or {}).get("Quirks") or {}
            installed = q.get("ResizeAppleGpuBars") == -1 and isinstance(uq.get("ResizeGpuBars"), int) and uq["ResizeGpuBars"] >= 0
            if q.get("ResizeAppleGpuBars") != 0 and not installed:
                change("nullmoth-installer-bar", str(q.get("ResizeAppleGpuBars")), "0", "keeps the installer's screen alive on a Resizable BAR NVIDIA card")
                q["ResizeAppleGpuBars"] = 0
    elif "nvaccel=1" in nv_args and not hw:
        problems.append("the config carries the NullMoth driver's boot-args; pass --report Report.json to check the rest")
    if boot_logs or stopped_at:
        texts = bootfix.read_logs(boot_logs)
        bootfix.apply(target, result, texts, change, stopped_at)
        problems += bootfix.apply_after_handoff(target, texts, stopped_at, change)["report"]
    if order:
        reorder(target)
        fixes += ["kext-order: " + o for o in order]
    # NullMoth's own drivers for this PC: named here, placed (switched off, from the pinned mirror package) after the write
    kdir = os.path.join(os.path.dirname(cfg_path), "Kexts")
    nvidia = bool(hw and nullmoth.cards(hw))
    ours = []
    if hw:
        ours = [("own_gpu", n, own_gpu.DRIVERS[n][2]) for n in own_gpu.wanted(hw, kdir, macos)]
        ours += [("own_experimental", n, "experimental driver") for n in own_experimental.wanted(kdir, nvidia)
                 if not os.path.exists(os.path.join(kdir, n + ".kext"))]
        listed = {str(k.get("BundlePath", "")).split("/")[-1] for k in (cfg.get("Kernel") or {}).get("Add") or []}
        ours = [o for o in ours if o[1] + ".kext" not in listed]
        fixes += [f"nullmoth-driver: (none) -> {n}.kext, switched off ({what}; turn it on in the 1401 Mac app)" for _, n, what in ours]
    written = None
    if fix and fixes:
        backup = cfg_path + ".1401-backup-" + time.strftime("%Y%m%d-%H%M%S")
        shutil.copy2(cfg_path, backup)
        tmp = cfg_path + ".tmp"
        with open(tmp, "wb") as fh:
            plistlib.dump(cfg, fh)
        os.replace(tmp, cfg_path)
        written = {"config": cfg_path, "backup": backup}
        placed_notes = []
        if any(o[0] == "own_gpu" for o in ours):
            own_gpu.place(efi_parent, placed_notes, hw, fetch=mirror.fetch, macos=macos)
        if any(o[0] == "own_experimental" for o in ours):
            own_experimental.place(efi_parent, placed_notes, nvidia=nvidia, fetch=mirror.fetch)
        notes += placed_notes
        problems = [x for x in problems if x.startswith("the config carries")]
        # a driver that could not be fetched is said, never passed over as fixed
        problems += [f"{n}.kext could not be added ({'; '.join(placed_notes) or 'no reason given'})"
                     for _, n, _ in ours if not os.path.isdir(os.path.join(kdir, n + ".kext"))]
        try:
            problems += validate.invariants(efi_parent)   # what is still wrong in the file as written
        except Exception as error:
            problems.append(f"file check could not run: {type(error).__name__}: {error}")
    return {"ok": not problems and (not fixes or bool(written)), "problems": problems,
            ("fixed" if written else "would_fix"): fixes, "written": written, "notes": notes}


def to_27(root, kit_path, report=None, apple_fetched="", apple_work=""):
    """A user's own (macOS 26) EFI made into macOS 27 startup files by the v3 kit, the same apply() a Liberator build and
    Golden Gate use. Run on the app's copy, never the user's original. -> (changes, notices); KitError says what stops it."""
    from . import v3_macos27  # noqa: PLC0415
    cfg_path = find_oc(root)
    if not cfg_path:
        raise v3_macos27.KitError("no EFI/OC/config.plist under " + root)
    efi_parent = os.path.dirname(os.path.dirname(os.path.dirname(cfg_path)))
    hw = {}
    if report:
        with open(report, encoding="utf-8") as fh:
            hw = json.load(fh)
    kit, notices = v3_macos27.require_kit(kit_path), []
    # Apple's files the kit takes from this machine: exactly as a macOS 27 build does (engine: fetch_missing with
    # --apple-fetched / --apple-work, default NMX_APPLE_FETCHED / NMX_APPLE_WORK)
    apple_dir = v3_macos27.fetch_missing(kit, apple_fetched, apple_work, notices)
    return v3_macos27.apply(efi_parent, kit, notices, hw, apple_dir=apple_dir), notices


def _plist_copy(cfg):
    return plistlib.loads(plistlib.dumps(cfg))


def main(argv=None):
    import argparse  # noqa: PLC0415
    ap = argparse.ArgumentParser(prog="1401 efidoctor")
    ap.add_argument("root")
    ap.add_argument("--report")
    ap.add_argument("--boot-log", action="append", default=[])
    ap.add_argument("--fix", action="store_true")
    ap.add_argument("--stopped-at", default="")
    ap.add_argument("--macos", default=None)
    ap.add_argument("--v3-kit", default=None, help="make this (copied) EFI into macOS 27 startup files with the v3 kit")
    ap.add_argument("--apple-fetched", default="")
    ap.add_argument("--apple-work", default="")
    a = ap.parse_args(argv)
    if a.v3_kit:
        from . import v3_macos27  # noqa: PLC0415
        from .engine import MacosNotOffered  # noqa: PLC0415 - require_kit's own refusal (no kit, or a kit that fails its checks)
        try:
            changes, notices = to_27(a.root, a.v3_kit, a.report, a.apple_fetched, a.apple_work)
        except (v3_macos27.KitError, MacosNotOffered) as e:
            print("  problem: macOS 27: " + str(e))
            print(json.dumps({"ok": False, "problems": ["macOS 27: " + str(e)]}))
            return 1
        for c in changes:
            print("  fixed: macOS 27: " + (c if isinstance(c, str) else json.dumps(c, default=str)))
        for n in notices:
            print("  note: " + str(n))
        print(json.dumps({"ok": True, "changes": len(changes)}))
        return 0
    out = check(a.root, a.report, a.boot_log, a.fix, a.stopped_at[:500], a.macos)
    for f in out["problems"]:
        print("  problem: " + f)
    for f in out.get("fixed") or out.get("would_fix") or []:
        print(("  fixed: " if out["written"] else "  needs fixing (run with --fix): ") + f)
    for f in out.get("notes") or []:
        print("  note: " + f.removeprefix("note: "))
    if not out["problems"] and not (out.get("fixed") or out.get("would_fix")):
        print("  no problems found")
    print(json.dumps(out))
    return 0 if out["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
