"""Intel Bluetooth on macOS 26.5 and later.

The engine fetches IntelBluetoothFirmware, IntelBTPatcher and IntelBluetoothInjector as one build (2.5.0) from the
Dortania build repository. From 26.5 the firmware loader needs the lshbluesky 2.5.3 release, and BlueToolFixup 2.7.5
(a fork of the acidanthera kext) with it. A build that targets "macOS 26" asks for the newest 26.x, which reaches this
module as Darwin 25.99.99, so the newer pair is used there; an explicit older target keeps the engine's own build.

Both archives are fetched from their authors at the pinned size and SHA-256 and never rehosted by NullMoth.
The boot argument the pair needs is not changed here: policy.py already adds -ibtcompatbeta on macOS 26, and the other
reported argument (-btlfxallowanyaddr) is not added until a hardware test shows which one this pair wants.
"""
MIN_DARWIN = (25, 5, 0)

_IBT = ("https://github.com/lshbluesky/IntelBluetoothFirmware/releases/download/v2.5.3/IntelBluetooth-2.5.3-RELEASE.zip",
        11716822, "8ae1cad6edf39f524bf5a106b88a2ddfd27744c12612f631b451d4017ff8b70b")
_BTF = ("https://github.com/Ersiter/Eric-BlueToolFixup/releases/download/2.7.5/BlueToolFixup-2.7.5-Release.zip",
        22270, "842c82fac462e91d9564f9f4666555084549868bb5a9ca6af917ca563db0e4d0")
INTEL_KEXTS = ("IntelBluetoothFirmware", "IntelBTPatcher", "IntelBluetoothInjector")
PINS = {**{name: _IBT for name in INTEL_KEXTS}, "BlueToolFixup": _BTF}


def _darwin(v):
    try:
        return tuple(int(x) for x in (str(v).split(".") + ["0", "0"])[:3])
    except ValueError:
        return (0, 0, 0)


def apply_kexts(ocpe, macos_version, notices):
    """Points the selected Intel Bluetooth kexts (and BlueToolFixup with them) at the 26.5+ builds. Returns the names
    changed. Fail-safe: a problem becomes a notice, never an error."""
    if _darwin(macos_version) < MIN_DARWIN:
        return []
    try:
        by_name = {k.name: k for k in ocpe.k.kexts}
        if not any(by_name[n].checked for n in INTEL_KEXTS if n in by_name):
            return []
        changed = []
        for name, (url, size, sha) in PINS.items():
            kext = by_name.get(name)
            if kext is not None and kext.checked:
                kext.download_info = {"id": size, "url": url, "sha256": sha}
                changed.append(name)
        if changed:
            notices.append("Intel Bluetooth on macOS 26.5 and later uses IntelBluetoothFirmware 2.5.3 and BlueToolFixup 2.7.5 "
                           "(fetched from their authors).")
        return changed
    except Exception as e:  # noqa: BLE001 - an add-on must never break the whole build
        notices.append(f"Intel Bluetooth pins could not be applied: {type(e).__name__}: {e}")
        return []
