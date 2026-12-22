"""AppleHDA.kext from the user's own Apple-installed macOS 15 or 26 volume, on that Mac.

The AppleALC audio option needs Apple's AppleHDA. Our package must not carry it, and Apple's own update packages cannot be
read for it (see the note in fetch_apple.py). A Mac that has (or had) Sequoia or Tahoe installed by Apple holds the kext
itself, so it is copied from there: scanned among the mounted volumes, accepted only when the volume is an Apple-sealed system volume
(diskutil's Sealed state) and says it is macOS 15 or 26. A per-file code signature is recorded but not required. Copied, never moved; the source volume and build are recorded beside the copy.

Off unless Policy.apple_audio_from_apple is set. When no suitable volume exists the caller keeps today's path unchanged and
the log line from `no_source_note()` says so. UNVERIFIED on a real Mac until one run: that the kext folder is present in
/System/Library/Extensions of Sequoia and Tahoe system volumes (it is on 15; on 26 Apple dropped AppleHDA, so a 26 volume
usually has none and is skipped), and the real key name and values of the seal state in `diskutil info -plist` (see seal_state).
"""
import json
import os
import plistlib
import shutil
import subprocess

from p1401.fetch_apple import apple_signature

KEXT = "AppleHDA.kext"
EXTENSIONS = os.path.join("System", "Library", "Extensions")
SYSTEM_VERSION = os.path.join("System", "Library", "CoreServices", "SystemVersion.plist")
ACCEPTED_MAJORS = (15, 26)
RECORD = "AppleHDA.source.json"


def _volumes(root):
    out = [root] if root == "/" else []
    try:
        names = sorted(os.listdir(root if root != "/" else "/Volumes"))
    except OSError:
        return out
    base = root if root != "/" else "/Volumes"
    return out + [os.path.join(base, n) for n in names if os.path.isdir(os.path.join(base, n))]


def system_version(volume):
    """(product_version, build) from the volume's SystemVersion.plist, or None."""
    try:
        with open(os.path.join(volume, SYSTEM_VERSION), "rb") as fh:
            pl = plistlib.load(fh)
        return str(pl.get("ProductVersion", "")), str(pl.get("ProductBuildVersion", ""))
    except (OSError, plistlib.InvalidFileException, ValueError):
        return None


def seal_state(volume, run=None):
    """"sealed", "broken", "unsealed" or "unknown" for a volume, from `diskutil info -plist`. Apple covers its system
    kexts with the sealed system volume, not with a signature on each file (only about 1 in 70 pass codesign), so the seal
    is the proof of origin. UNVERIFIED key names until one real output is read: the key is taken to be "Sealed" with the
    values Yes / No / Broken (as `diskutil apfs list` prints them), or a boolean."""
    run = run or subprocess.run
    try:
        r = run(["/usr/sbin/diskutil", "info", "-plist", volume], capture_output=True, timeout=60)
        if r.returncode != 0:
            return "unknown"
        return parse_seal(plistlib.loads(r.stdout))
    except (OSError, subprocess.SubprocessError, plistlib.InvalidFileException, ValueError):
        return "unknown"


def parse_seal(info):
    v = info.get("Sealed") if isinstance(info, dict) else None
    if v is True:
        return "sealed"
    if v is False:
        return "unsealed"
    if isinstance(v, str):
        return {"yes": "sealed", "no": "unsealed", "broken": "broken"}.get(v.strip().lower(), "unknown")
    return "unknown"


def scan(roots=("/Volumes",), signature=None, seal=None):
    """Every volume looked at, with what was decided: [{volume, version, build, seal, signature, state}], state one of
    "usable", "no kext", "no version", "wrong version", "unsealed", "broken seal", "seal unknown". The seal decides;
    the per-file signature is only recorded (system kexts are mostly not signed one by one)."""
    signature = signature or apple_signature
    seal = seal or seal_state
    out = []
    seen = set()
    for root in roots:
        for vol in _volumes(root):
            real = os.path.realpath(vol)
            if real in seen:
                continue
            seen.add(real)
            ver = system_version(vol)
            kext = os.path.join(vol, EXTENSIONS, KEXT)
            row = {"volume": vol, "version": ver[0] if ver else "", "build": ver[1] if ver else "", "kext": kext}
            if not os.path.isdir(kext):
                row["state"] = "no kext"
            elif not ver:
                row["state"] = "no version"
            else:
                try:
                    major = int(ver[0].split(".")[0])
                except ValueError:
                    major = -1
                if major not in ACCEPTED_MAJORS:
                    row["state"] = "wrong version"
                else:
                    st = seal(vol)
                    row["seal"] = st
                    row["signature"] = signature(kext)      # extra, never a requirement
                    row["state"] = {"sealed": "usable", "broken": "broken seal", "unsealed": "unsealed"}.get(st, "seal unknown")
            out.append(row)
    return out


def find_source(roots=("/Volumes",), signature=None, seal=None):
    """The first usable volume (an Apple-sealed system volume), newest macOS first, and everything scanned."""
    rows = scan(roots, signature, seal)
    usable = [r for r in rows if r["state"] == "usable"]
    usable.sort(key=lambda r: [int(x) for x in r["version"].split(".") if x.isdigit()], reverse=True)
    return (usable[0] if usable else None), rows


def copy_kext(src_row, dest, signature=None):
    """Copies (never moves) the kext into `dest`, checks the copy's signature again, writes the source record. Returns the
    copy's path; raises OSError when it cannot."""
    signature = signature or apple_signature
    target = os.path.join(dest, KEXT)
    if os.path.exists(target):
        raise OSError(f"{target} already exists; not overwritten")
    os.makedirs(dest, exist_ok=True)
    shutil.copytree(src_row["kext"], target, symlinks=True)
    sig = signature(target)                      # recorded only: system kexts are covered by the seal
    with open(os.path.join(dest, RECORD), "w", encoding="utf-8") as fh:
        json.dump({"source_volume": src_row["volume"], "product_version": src_row["version"],
                   "build": src_row["build"], "seal": src_row.get("seal", ""), "signature": sig}, fh, indent=1)
    return target


BROKEN_NOTE = ("this volume's Apple seal is broken (modified system), so its AppleHDA can't be proven to be Apple's; "
               "using today's audio path")


def no_source_note(rows):
    """The log line for 'nothing suitable': what was looked at and why each was refused."""
    if not rows:
        return "no volumes were found to look for AppleHDA on; the current audio path is used unchanged"
    broken = [r for r in rows if r["state"] == "broken seal"]
    lead = "; ".join(f"{os.path.basename(r['volume']) or '/'}: {BROKEN_NOTE}" for r in broken[:4])
    why = "; ".join(f"{os.path.basename(r['volume']) or '/'}: {r['state']}" for r in rows if r["state"] != "broken seal")
    if broken and not why:
        return lead
    if broken:
        return f"{lead}; other volumes: {why}"
    return f"no Apple-installed macOS 15 or 26 volume with an Apple-sealed AppleHDA ({why}); the current audio path is used unchanged"


def plan(tahoe_audio, from_apple, roots=("/Volumes",), signature=None, seal=None):
    """The AppleALC option's AppleHDA source. Flag off or another audio choice: nothing changes."""
    if tahoe_audio != "applealc":
        return {"applehda": None}
    if not from_apple:
        return {"applehda": "current-path"}
    row, rows = find_source(roots, signature, seal)
    if not row:
        return {"applehda": "current-path", "log": no_source_note(rows)}
    return {"applehda": "own-volume", "volume": row["volume"], "version": row["version"], "build": row["build"],
            "kext": row["kext"]}
