"""Known-difficult NVMe drives. macOS has no third-party NVMe driver: a drive either answers the generic one or it
does not appear in the installer at all. Several OEM (laptop/prebuilt) NVMe families either go unseen or stall the
install, and the person finds out only after the long download and build. This classifies the drive models the scan
recorded (Storage Drives section, carried on the raw report) so the build can warn before that time is spent, and
enable NVMeFix for the families a power-state fix is known to help.

Reads from the raw scan, not the compatibility-cleaned report: the Storage Drives section is 1401's own, so the
upstream schema drops it from the cleaned copy.
"""
import re

# OEM NVMe families reported unseen by the macOS installer (no disk in Disk Utility / "Recovery doesn't detect my
# drive"). There is no software fix; the install target has to be a different SSD. Windows reports the drive by its
# part number, not the marketing name, so these match the part number too. Samsung PM9C1a is MZVL2...HCJQ (client) and
# MZAL8... (BGA): the HCJQ suffix is the distinguishing part - the PM9A1 (MZVL2...HC{LR,JR}) on the same MZVL2 prefix
# boots, so the prefix alone must not be used.
_UNSEEN = (
    (re.compile(r"\bPM9C1a\b|\bMZVL2\w*HCJQ|\bMZAL8", re.I), "Samsung PM9C1a"),
)
# OEM NVMe that reaches the installer but stalls or drops out under macOS's power management; NVMeFix (bundled with
# OpenCore) applies the APST/power-state fix these need. Matched by marketing name and by part-number prefix, each
# verified against the strings in uploaded reports and the vendors' own part-number schemes.
_NVMEFIX = (
    (re.compile(r"\bPM981a?\b|\bMZVLB", re.I), "Samsung PM981"),            # MZVLB...
    (re.compile(r"\bPM983\b|\bMZ1LB|\bMZQLB", re.I), "Samsung PM983"),      # MZ1LB.../MZQLB...
    (re.compile(r"\bPM991a?\b|\bMZALQ|\bMZVLQ", re.I), "Samsung PM991"),    # MZALQ.../MZVLQ...
    (re.compile(r"\bMicron\b.*\b(2200|2300|2400|2450|3400)\b|\bMTFD[HK]BA", re.I), "Micron OEM NVMe"),  # MTFDHBA/MTFDKBA
    (re.compile(r"\bBC50[15]\b|\bBC711\b|\bHF[MS]\d", re.I), "SK hynix BC-series"),  # HFM.../HFS... (not HFSPLUS)
    (re.compile(r"\bKBG[45]\w|\bKXG\d", re.I), "Kioxia BG/XG-series"),      # KBG4.../KBG5.../KXG6...
    (re.compile(r"\bOM[38]P[DG]P[34]\b", re.I), "Kingston OM-series"),
)

# NVMe drives that panic macOS ("nvme: 3rd party NVMe controller", "Loss of MMIO space", identify or write timeouts),
# counted from decoded field panics. Matched by the model string Windows reports, and by the controller's PCI id
# ("VVVV-DDDD", from the scan's Storage Controllers section) for drives whose model string names nothing. Nothing here
# is a confirmed fix: it only warns, and the build stays installable. Lexar is not listed because working Lexar models
# exist and the panicking ones were not identified by model.
_PANICS = (
    (re.compile(r"\bSamsung SSD 9100 PRO\b|\b9100 PRO\b", re.I), "Samsung SSD 9100 PRO"),
    (re.compile(r"\bSN350\b|\bWD[_ ]?Green SN350\b", re.I), "WD Green SN350"),
    (re.compile(r"\bGAMMIX S70\b", re.I), "XPG GAMMIX S70"),
    (re.compile(r"\bZHITAI\b|\bTiPro ?7000\b", re.I), "ZHITAI TiPro7000"),
    (re.compile(r"\bRocket 4 Plus\b", re.I), "Sabrent Rocket 4 Plus"),
    (re.compile(r"\bAG4512G", re.I), "GIGABYTE AG4512G"),
    (re.compile(r"\bCT500P310", re.I), "Crucial P310"),
    (re.compile(r"\bSSSTC CL1\b|\bCL1-8D128\b", re.I), "SSSTC CL1"),
    (re.compile(r"\bE2M2\b", re.I), "E2M2"),
    (re.compile(r"\bLongsys\b", re.I), "Longsys"),
)
_PANIC_IDS = {
    "144D-A810": "Samsung SSD 9100 PRO",
    "1D97-5216": "Longsys NVMe controller",
    "1D97-1602": "Longsys NVMe controller",
    "1CC1-5236": "XPG GAMMIX S70",
    "1E49-0041": "ZHITAI TiPro7000",
    "1217-8760": "E2M2",
    "15B7-5019": "WD Green SN350",
    "1987-5018": "Sabrent Rocket 4 Plus",
    "1987-5016": "GIGABYTE AG4512G",
    "C0A9-5426": "Crucial P310",
    "1E95-9100": "SSSTC CL1",
    "1C5C-174A": "SK hynix NVMe controller",
    "1E81-6C14": "Ramaxel NVMe controller",
}


def _fixed_drives(raw_hardware):
    """(name, model) for every internal (non-USB) drive the scan recorded. USB is the install stick, never the target."""
    drives = (raw_hardware or {}).get("Storage Drives")
    if not isinstance(drives, dict):
        return []
    out = []
    for name, props in drives.items():
        if not isinstance(props, dict):
            continue
        if str(props.get("Bus Type") or "").upper() == "USB":
            continue
        model = str(props.get("Model") or name or "").strip()
        if model:
            out.append((str(name), model))
    return out


def _match(model, table):
    for pattern, label in table:
        if pattern.search(model):
            return label
    return None


def unseen_drives(raw_hardware):
    """Internal drives whose family the macOS installer does not show (model label, de-duplicated)."""
    seen = []
    for _, model in _fixed_drives(raw_hardware):
        label = _match(model, _UNSEEN)
        if label and label not in seen:
            seen.append(label)
    return seen


def wants_nvmefix(raw_hardware):
    return any(_match(model, _NVMEFIX) for _, model in _fixed_drives(raw_hardware))


def panic_drives(raw_hardware):
    """Labels (de-duplicated) of internal drives, or NVMe controllers by PCI id, known to panic macOS."""
    seen = []
    for _, model in _fixed_drives(raw_hardware):
        label = _match(model, _PANICS)
        if label and label not in seen:
            seen.append(label)
    ctrls = (raw_hardware or {}).get("Storage Controllers")
    if isinstance(ctrls, dict):
        for props in ctrls.values():
            did = str((props or {}).get("Device ID") or "").upper() if isinstance(props, dict) else ""
            label = _PANIC_IDS.get(did)
            if label and label not in seen:
                seen.append(label)
    return seen


def any_supported_fixed_drive(raw_hardware):
    """True when at least one internal drive is not in the unseen set, so a build still has a target."""
    fixed = _fixed_drives(raw_hardware)
    return any(_match(model, _UNSEEN) is None for _, model in fixed) if fixed else True


def warning(raw_hardware):
    """The one-line caution to show before the build, or '' when the drives raise nothing."""
    unseen = unseen_drives(raw_hardware)
    parts = []
    if unseen:
        where = "the only internal drive is" if not any_supported_fixed_drive(raw_hardware) else "an internal drive is"
        parts.append("The macOS installer does not detect " + ", ".join(unseen)
                     + " (" + where + " this family); install macOS to a different SSD if no disk appears.")
    panics = panic_drives(raw_hardware)
    if panics:
        parts.append("macOS may panic with " + ", ".join(panics) + " (the NVMe driver stops with 'nvme: 3rd party NVMe "
                     "controller'). Install macOS to a different SSD, or use another model, if the first start stops.")
    if wants_nvmefix(raw_hardware):
        parts.append("This PC has an OEM NVMe drive that can drop out under macOS power management; the build enables "
                     "NVMeFix for it.")
    return " ".join(parts)
