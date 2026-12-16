#!/usr/bin/env python3
"""fork_nouveau_members.py <xkpi root>: struct members nouveau (Linux 6.14) reads that the xkpi LinuxKPI copy lacks. Idempotent.

A struct cannot be extended from a shim header, so this edits two xkpi files in place (anchored on exact text, asserted counts,
written with os.replace; refuses a symlink so the shared original is never reached through a scratch copy's link):
  override/include/linux/pci.h     struct pci_bus gains max_bus_speed (nvkm pcie.c); struct pci_dev gains pm_cap (nouveau_drm.c)
  fbroot/contrib/dev/acpica/include/actypes.h
       ACPICA names its members Type / Integer.Value / Buffer.Length / Pointer / Count; Linux's copy lowercases them and
       nouveau (nvkm bios shadowacpi.c, gsp r535.c) uses the lowercase names. The lowercase members are added as further union
       members / anonymous unions over the SAME storage, so the layout is the one ACPICA already has."""
import os, sys, pathlib

root = pathlib.Path(sys.argv[1])


def edit(rel, pairs):
    p = root / rel
    if p.is_symlink() or not p.is_file():
        sys.exit(f'{p}: not a regular file (symlink or missing); refusing')
    s = p.read_text()
    changed = False
    for old, new, marker in pairs:
        if marker in s:
            continue
        if s.count(old) != 1:
            sys.exit(f'{rel}: anchor found {s.count(old)} times (want 1): {old[:60]!r}')
        s = s.replace(old, new)
        changed = True
    if changed:
        tmp = p.with_name(p.name + '.new')
        tmp.write_text(s)
        os.replace(tmp, p)
    print(('patched ' if changed else 'already ') + rel)


edit('override/include/linux/pci.h', [
    ('\tint\t\tdomain;\n\tint\t\tnumber;\n};', '\tint\t\tdomain;\n\tint\t\tnumber;\n\tint\t\tmax_bus_speed;\t/* nmx: nvkm pcie.c */\n};', 'nmx: nvkm pcie.c'),
    ('\tuint32_t\t\tclass;\n', '\tuint32_t\t\tclass;\n\tuint8_t\t\t\tpm_cap;\t/* nmx: nouveau_drm.c saves and clears it */\n', 'nmx: nouveau_drm.c'),
])
edit('fbroot/contrib/dev/acpica/include/actypes.h', [
    ('    ACPI_OBJECT_TYPE                Type;   /* See definition of AcpiNsType for values */\n    struct\n    {\n        ACPI_OBJECT_TYPE                Type;       /* ACPI_TYPE_INTEGER */',
     '    ACPI_OBJECT_TYPE                Type;   /* See definition of AcpiNsType for values */\n    ACPI_OBJECT_TYPE                type;   /* nmx: Linux spelling */\n    struct\n    {\n        ACPI_OBJECT_TYPE                Type;       /* ACPI_TYPE_INTEGER */',
     'nmx: Linux spelling'),
    ('    } PowerResource;\n\n} ACPI_OBJECT;',
     '    } PowerResource;\n\n    /* nmx: Linux spelling, same storage as the members above */\n'
     '    struct { ACPI_OBJECT_TYPE type; UINT64 value; } integer;\n'
     '    struct { ACPI_OBJECT_TYPE type; UINT32 length; char *pointer; } string;\n'
     '    struct { ACPI_OBJECT_TYPE type; UINT32 length; UINT8 *pointer; } buffer;\n'
     '    struct { ACPI_OBJECT_TYPE type; UINT32 count; union acpi_object *elements; } package;\n\n} ACPI_OBJECT;',
     'nmx: Linux spelling, same storage'),
    ('    UINT32                          Count;\n    ACPI_OBJECT                     *Pointer;\n',
     '    union { UINT32 Count; UINT32 count; };            /* nmx: Linux spelling */\n    union { ACPI_OBJECT *Pointer; ACPI_OBJECT *pointer; };\n',
     'UINT32 count; };'),
    ('    ACPI_SIZE                       Length;         /* Length in bytes of the buffer */\n    void                            *Pointer;       /* pointer to buffer */\n',
     '    union { ACPI_SIZE Length; ACPI_SIZE length; };    /* nmx: Linux spelling */\n    union { void *Pointer; void *pointer; };\n',
     'ACPI_SIZE length; };'),
])
