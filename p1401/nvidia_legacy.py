"""NVIDIA cards older than Turing (Kepler, Maxwell, Pascal): the build notice that names what the PC will get.

The NullMoth NVIDIA driver needs a GSP, which starts at Turing (device ids 1E00 and up). Older cards have no driver
1401 can offer, so macOS installs and runs on the firmware framebuffer: the desktop and apps work, with no graphics
acceleration. For Kepler on macOS 15 and 26 the notice also points at the OpenCore Legacy Patcher project's own Kepler
patch set. That project is not ours, is not installed by 1401, and is named only as a link (driver sourcing tier 3).

The id ranges are the ones the route notes use (routes/ROUTE-NVIDIA-LEGACY.md section 5, step N1). An id below 1E00
outside every range here is still pre-Turing and gets the generic sentence without a family name. This module only
classifies and explains; it changes no config.
"""

NVIDIA_VENDOR = "10DE"
TURING_FIRST = 0x1E00

KEPLER = "Kepler"
MAXWELL = "Maxwell"
PASCAL = "Pascal"
OTHER = "pre-Turing"

# (lo, hi, family). Inclusive 16-bit device-id ranges.
_RANGES = (
    (0x0FC0, 0x0FFF, KEPLER), (0x1000, 0x103F, KEPLER), (0x1180, 0x11FF, KEPLER), (0x1280, 0x12BF, KEPLER),
    (0x1340, 0x13BF, MAXWELL), (0x13C0, 0x1431, MAXWELL), (0x17C0, 0x17FD, MAXWELL),
    (0x1B00, 0x1BE1, PASCAL), (0x1C00, 0x1CFB, PASCAL), (0x1D01, 0x1D56, PASCAL),
)

OCLP_URL = "https://github.com/lzhoang2801/OpenCore-Legacy-Patcher"

_BASE = ("Graphics: {name} ({family}) is not supported by the NullMoth driver (it needs a Turing, RTX 20, or newer "
         "card). macOS installs and runs on the firmware framebuffer: the desktop and apps work, with no graphics "
         "acceleration.")
_KEPLER_EXTRA = (" On macOS 15 or 26 the OpenCore Legacy Patcher project has a community Kepler patch set; it is not "
                 "ours and 1401 does not install it: " + OCLP_URL)


def _pid(gpu):
    did = (gpu.get("Device ID") or "").upper()
    return did[5:] if did.startswith(NVIDIA_VENDOR + "-") else ""


def classify(gpu):
    """The family of a pre-Turing NVIDIA GPU, or None for any other GPU (including every Turing or newer id)."""
    pid = _pid(gpu)
    try:
        dev = int(pid, 16)
    except ValueError:
        return None
    if len(pid) != 4 or dev >= TURING_FIRST or dev == 0:
        return None
    for lo, hi, family in _RANGES:
        if lo <= dev <= hi:
            return family
    return OTHER


def note(name, gpu):
    family = classify(gpu)
    if family is None:
        return None
    label = family if family != OTHER else "older NVIDIA GPU"
    text = _BASE.format(name=name, family=label)
    if family == KEPLER:
        text += _KEPLER_EXTRA
    return text


def notes(report):
    """One notice per pre-Turing NVIDIA GPU in scan order; every other GPU is skipped."""
    out = []
    for name, gpu in (report.get("GPU") or {}).items():
        if isinstance(gpu, dict):
            n = note(name, gpu)
            if n:
                out.append(n)
    return out
