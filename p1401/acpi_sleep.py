"""Wake sources the firmware leaves armed that make a Mac-identified PC wake at once, or never sleep.

Most laptop and desktop DSDTs declare Method GPRW (the general wake-source table) and many declare UPRW (the USB
wake-source table). With macOS they leave USB, PCIe and the lid armed so the machine wakes the moment it sleeps. The
usual OpenCore repair (Dortania "Fixing Sleep", SSDT-GPRW and SSDT-UPRW) is rebuilt here from the machine's own tables:
  1. ACPI > Patch renames the declaration (the Method opcode, its length and the name, so callers are left alone) to
     XPRW (GPRW) or XURW (UPRW), limited to the table that declares it (its signature and OEM Table ID);
  2. a small SSDT declares the method again at the same path. Under macOS the USB wake sources 0x6D and 0x0D report no
     wake state; every other source, and every other OS, reaches the firmware's own method under its new name.
A machine whose tables do not declare the method is not touched, and a table that cannot be read is named, not guessed.
"""
import os
import plistlib

from . import acpi_shims, dsdt_pass1

RULE = "acpi-sleep-wake"
OEM = b"NULMTH"

# method, new name for the firmware's own method, shipped table, comment. GPRW and UPRW get different new names so a
# machine that declares both can have both repaired.
METHODS = (
    (b"GPRW", b"XPRW", "SSDT-GPRW.aml", "GPRW: USB wake sources report no wake state under macOS"),
    (b"UPRW", b"XURW", "SSDT-UPRW.aml", "UPRW: USB wake source 0x6D reports no wake state under macOS"),
)
USB_WAKE_SOURCES = (0x6D, 0x0D)


def _osi_darwin():
    return b"_OSI\x0d" + b"Darwin\x00"


def _if(predicate, body):
    return b"\xa0" + dsdt_pass1._encode_pkglen(len(predicate) + len(body)) + predicate + body


def _arg0_is(value):
    return b"\x93\x68\x0a" + bytes([value])                    # LEqual (Arg0, value)


def _return_wake_pair(value):
    package = b"\x12" + dsdt_pass1._encode_pkglen(1 + 3) + b"\x02" + b"\x0a" + bytes([value]) + b"\x00"
    return b"\xa4" + package                                    # Return (Package (2) {value, Zero})


def stub_table(method, renamed, path, argc=2):
    """SSDT that declares `method` at `path` again. Darwin gets the wake-source answer, everything else the original."""
    if method == b"GPRW":
        darwin = b"".join(_if(_arg0_is(v), _return_wake_pair(v)) for v in USB_WAKE_SOURCES)
    else:
        darwin = _if(_arg0_is(0x6D), b"\xa4\x00")               # Return (Zero)
    call = b"\xa4" + renamed + b"\x68\x69"                      # Return (renamed (Arg0, Arg1))
    body = method + bytes([argc & 7]) + _if(_osi_darwin(), darwin) + call
    m = b"\x14" + dsdt_pass1._encode_pkglen(len(body)) + body
    # External (path.RENAMED, MethodObj, argc) and, for a scoped table, External (path, DeviceObj): the standard SSDT-GPRW
    # carries them so a compiler or disassembler sees the call as a method call with its arguments (without it iasl infers
    # an IntObj and shows "Return (XPRW)" with stray Arg0 Arg1). ACPICA at run time resolves the call by name either way.
    # Check with iasl on a built table:  iasl -d SSDT-GPRW.aml && grep -n External SSDT-GPRW.dsl
    #   expected: External (_SB_.PCI0.XPRW, MethodObj)    // 2 Arguments  and  External (_SB_.PCI0, DeviceObj)
    ext = b"\x15" + acpi_shims._namepath(tuple(path) + (renamed,)) + b"\x08" + bytes([argc & 7])
    if path:
        ext += b"\x15" + acpi_shims._namepath(path) + b"\x06\x00"
        scope_body = acpi_shims._namepath(path) + m
        m = b"\x10" + dsdt_pass1._encode_pkglen(len(scope_body)) + scope_body
    return acpi_shims._table(ext + m, method)


def find_wake_methods(acpi_dir):
    """([{'method', 'file', 'signature', 'oem_table_id', 'path', 'argc', 'head'}], [unread notes]) for every table (the
    DSDT included) that declares Method GPRW or UPRW with two arguments."""
    found, unread = [], []
    for name in sorted(os.listdir(acpi_dir)):
        if not name.lower().endswith(".aml"):
            continue
        try:
            with open(os.path.join(acpi_dir, name), "rb") as fh:
                data = fh.read(16 * 1024 * 1024)
        except OSError:
            continue
        if data[:4] not in (b"DSDT", b"SSDT") or not any(m in data for m, *_ in METHODS):
            continue
        try:
            methods = dsdt_pass1.methods_defined(data)
        except (dsdt_pass1.Unsupported, IndexError, ValueError) as e:
            unread.append(f"{name}: {e}")
            continue
        for path, (argc, at) in methods.items():
            for method, *_ in METHODS:
                if path and path[-1] == method and argc == 2:
                    _, nl = dsdt_pass1._pkglen(data, at + 1)
                    head = data[at:at + 1 + nl + 4]
                    if data.count(head) != 1:
                        unread.append(f"{name}: {method.decode()} declaration is not unique")
                        continue
                    found.append({"method": method, "file": name, "signature": data[:4], "oem_table_id": data[16:24],
                                  "path": path[:-1], "argc": argc, "head": head})
    return found, unread


def apply(acpi_dir, out_dir):
    """Ships SSDT-GPRW.aml / SSDT-UPRW.aml and the matching rename patch for each declaring table. Returns change records."""
    if not os.path.isdir(acpi_dir):
        return []
    found, unread = find_wake_methods(acpi_dir)
    changes = [{"rule": RULE, "before": "", "after": "unchanged", "why": f"a wake method was seen but its table could not be read: {u}"}
               for u in unread]
    if not found:
        return changes
    oc = os.path.join(out_dir, "EFI", "OC")
    cfgp = os.path.join(oc, "config.plist")
    with open(cfgp, "rb") as fh:
        cfg = plistlib.load(fh)
    acpi = cfg.setdefault("ACPI", {})
    patches = acpi.setdefault("Patch", [])
    add = acpi.setdefault("Add", [])
    os.makedirs(os.path.join(oc, "ACPI"), exist_ok=True)
    done = []
    for method, renamed, shipped, comment in METHODS:
        mine = [f for f in found if f["method"] == method]
        if not mine:
            continue
        path = mine[0]["path"]
        if any(f["path"] != path for f in mine):
            changes.append({"rule": RULE, "before": f"{method.decode()} at different paths", "after": "first path only",
                            "why": "the tables declare it at different places; only the first is replaced"})
        with open(os.path.join(oc, "ACPI", shipped), "wb") as fh:
            fh.write(stub_table(method, renamed, path, mine[0]["argc"]))
        if not any((e.get("Path") or "").lower() == shipped.lower() for e in add):
            add.append({"Comment": comment, "Enabled": True, "Path": shipped})
        for f in mine:
            if f["path"] != path:
                continue
            find = f["head"]
            replace = find[:-4] + renamed
            if not any(p.get("Find") == find and p.get("OemTableId") == f["oem_table_id"] for p in patches):
                patches.append({"Base": "", "BaseSkip": 0, "Comment": f"{method.decode()} to {renamed.decode()} in {acpi_shims.table_name(f['oem_table_id'])}",
                                "Count": 0, "Enabled": True, "Find": find, "Limit": 0, "Mask": b"", "OemTableId": f["oem_table_id"],
                                "Replace": replace, "ReplaceMask": b"", "Skip": 0, "TableLength": 0,
                                "TableSignature": f["signature"]})
        done.append(method.decode())
    tmp = cfgp + ".tmp"
    with open(tmp, "wb") as fh:
        plistlib.dump(cfg, fh)
    os.replace(tmp, cfgp)
    changes.append({"rule": RULE, "before": ", ".join(done) + " as the firmware declares them",
                    "after": "renamed there; " + ", ".join(m[2] for m in METHODS if m[0].decode() in done) + " answer for macOS",
                    "why": "a wake source the firmware leaves armed makes the PC wake the moment it sleeps"})
    return changes
