"""Workstation and high-end-desktop Intel platforms: one plain sentence for the build's change list, never a config change.

- X79 / C600 (Sandy Bridge-E, Ivy Bridge-E): no AVX2, which macOS 13 and later need. Said plainly instead of leaving the
  user with a build that stops.
- W790 (Sapphire Rapids) and C621/C620 (Skylake-SP, Cascade Lake-SP): no public report of macOS on them; marked untested.
Chipset names come from the scan's Motherboard section; a CPU codename of Sandy/Ivy Bridge-E is read too, since the chipset
is often blank. The X299 'SetupVirtualMap off on ASUS BIOS 3006+' caveat is left to the boot-fix ladder, which already
flips that quirk from the boot log."""
import re

_NO_AVX2 = re.compile(r"X79(?!\d)|\bC60[0-9]\b", re.I)
_UNTESTED = re.compile(r"\b(?:W790|C62[0-9])\b", re.I)
_NO_AVX2_CODENAME = re.compile(r"sandy bridge[- ]e|ivy bridge[- ]e", re.I)


def _facts(raw):
    mb = (raw or {}).get("Motherboard") or {}
    cpu = (raw or {}).get("CPU") or {}
    chip = f"{mb.get('Chipset', '')} {mb.get('Name', '')}"
    return chip, str(cpu.get("Codename", ""))


def note(raw):
    chip, code = _facts(raw)
    if _NO_AVX2.search(chip) or _NO_AVX2_CODENAME.search(code):
        return ("This PC's platform (X79 / C600, Sandy Bridge-E or Ivy Bridge-E) has no AVX2, which macOS 13 and later "
                "need. macOS 15 and newer will not run on it; it is outside what 1401 can build.")
    if _UNTESTED.search(chip):
        return ("This PC's platform (W790 or C620/C621 workstation chipset) has no public report of macOS running on "
                "it. The build uses the settings of the nearest tested platform and is untested.")
    return ""
