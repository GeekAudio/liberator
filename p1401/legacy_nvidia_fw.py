"""Signed firmware for Maxwell 2, Pascal and Volta NVIDIA cards (RNV-N7): what is needed, and what to do when it is not right.

Kepler and Maxwell 1 (GM107/GM108) need no firmware file. Maxwell 2 (GM200/204/206), Pascal (GP100..GP108) and Volta
(GV100) load NVIDIA-signed files that live in linux-firmware, pinned in legacy_nvidia_firmware.json by tag, commit,
size and sha256. They are fetched on the user's machine from the pinned linux-firmware commit and never bundled or
mirrored (driver sourcing policy, tier 2). Nothing here downloads anything.

The chip is the chipset the driver reads from the card, not a PCI id range: an id does not name GM204 versus GM206
with certainty. A card whose files are missing or differ from the pin stays on display-only (no graphics engine)."""
import hashlib
import json
import os

HERE = os.path.dirname(os.path.abspath(__file__))
with open(os.path.join(HERE, "legacy_nvidia_firmware.json")) as _fh:
    MANIFEST = json.load(_fh)

DISPLAY_ONLY = "display-only"
OK = "ok"
NO_FILES_NEEDED = "none-needed"


def needed(chip):
    """The pinned file entries for a chipset name such as 'gp104', or [] when the chip needs none."""
    return list(MANIFEST["chips"].get((chip or "").lower(), []))


def check(chip, directory):
    """(state, reason). OK when every pinned file is present with the pinned size and sha256; NO_FILES_NEEDED for a chip
    without signed firmware; otherwise DISPLAY_ONLY with the first problem named."""
    files = needed(chip)
    if not files:
        return NO_FILES_NEEDED, "no signed firmware for " + (chip or "?")
    for f in files:
        p = os.path.join(directory, f["path"])
        if not os.path.isfile(p):
            return DISPLAY_ONLY, "missing " + f["path"]
        with open(p, "rb") as fh:
            data = fh.read()
        if len(data) != f["bytes"]:
            return DISPLAY_ONLY, "wrong size for %s: %d, pinned %d" % (f["path"], len(data), f["bytes"])
        if hashlib.sha256(data).hexdigest() != f["sha256"]:
            return DISPLAY_ONLY, "sha256 differs for " + f["path"]
    return OK, "%d files verified against linux-firmware %s" % (len(files), MANIFEST["tag"])
