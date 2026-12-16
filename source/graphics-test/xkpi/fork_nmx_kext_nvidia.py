#!/usr/bin/env python3
"""fork_nmx_kext_nvidia.py <xkpi xnu/nmx_kext.cpp> <output .cpp>: the IOKit glue only claims AMD and Intel display devices. This writes a
copy that also claims NVIDIA Kepler to Volta devices, opt-in like the others, and leaves the original untouched.
  - NVIDIA_VENDOR 0x10de; probe() accepts it only for the Kepler, Maxwell and Pascal device-id ranges
    (from pci.ids): Kepler 0FC0-0FFF 1000-103F 1180-11FF 1280-12BF, Maxwell 1340-13BF 13C0-1431
    17C0-17FD, Pascal 1B00-1BE1 1C00-1CFB 1D01-1D56; Volta GV100 1D81 1D83-1D84 1DB0-1DB8 1DBA 1DBD-1DBE 1DC1 1DF0 1DF2 1DF4-1DF6
    (the 21 GV100 ids; 1D81 is TITAN V, 1DBA Quadro GV100). Fermi and Turing and newer are
    outside them (Turing+ stays with the NVIDIA driver stack). nvkm still decides from the chip's own BOOT0 register.
  - opt-in boot argument nmxnvidia=<level> (the same levels as nmxamd / nmxintel), or the nullmoth-gpu device property. Without either, the
    device is left to macOS exactly as before, so installing a build with this glue changes nothing by itself.
Anchored on exact text with asserted counts."""
import sys

src, dst = sys.argv[1], sys.argv[2]
s = open(src).read()


def sub(old, new, count=1):
    global s
    if s.count(old) != count:
        sys.exit(f'anchor found {s.count(old)} times (want {count}): {old[:70]!r}')
    s = s.replace(old, new)


sub('#define INTEL_VENDOR 0x8086\n', '#define INTEL_VENDOR 0x8086\n#define NVIDIA_VENDOR 0x10de\n')
sub('static bool opted_in(IOPCIDevice *pci, uint16_t vendor)\n',
    '/* boot argument that opts a vendor in (and sets its level) */\n'
    'static const char *nmx_vendor_arg(uint16_t vendor)\n'
    '{\n    return vendor == AMD_VENDOR ? "nmxamd" : vendor == NVIDIA_VENDOR ? "nmxnvidia" : "nmxintel";\n}\n\n'
    '/* NVIDIA devices this driver may claim: Kepler, Maxwell, Pascal, Volta (ranges in the header of fork_nmx_kext_nvidia.py) */\n'
    'static bool nmx_nvidia_supported_id(uint16_t id)\n'
    '{\n'
    '    static const uint16_t r[][2] = {\n'
    '        {0x0fc0, 0x0fff}, {0x1000, 0x103f}, {0x1180, 0x11ff}, {0x1280, 0x12bf},   /* Kepler */\n'
    '        {0x1340, 0x13bf}, {0x13c0, 0x1431}, {0x17c0, 0x17fd},                     /* Maxwell */\n'
    '        {0x1b00, 0x1be1}, {0x1c00, 0x1cfb}, {0x1d01, 0x1d56},                     /* Pascal */\n'
    '        {0x1d81, 0x1d81}, {0x1d83, 0x1d84}, {0x1db0, 0x1db8}, {0x1dba, 0x1dba},   /* Volta GV100 */\n'
    '        {0x1dbd, 0x1dbe}, {0x1dc1, 0x1dc1}, {0x1df0, 0x1df0}, {0x1df2, 0x1df2}, {0x1df4, 0x1df6},\n'
    '    };\n'
    '    for (unsigned i = 0; i < sizeof(r) / sizeof(r[0]); i++)\n'
    '        if (id >= r[i][0] && id <= r[i][1])\n'
    '            return true;\n'
    '    return false;\n'
    '}\n\n'
    'static bool opted_in(IOPCIDevice *pci, uint16_t vendor)\n')
sub('vendor == AMD_VENDOR ? "nmxamd" : "nmxintel"', 'nmx_vendor_arg(vendor)', count=2)
sub('    if (vendor != AMD_VENDOR && vendor != INTEL_VENDOR)\n        return nullptr;\n',
    '    if (vendor != AMD_VENDOR && vendor != INTEL_VENDOR && vendor != NVIDIA_VENDOR)\n        return nullptr;\n'
    '    if (vendor == NVIDIA_VENDOR && !nmx_nvidia_supported_id(pci->configRead16(kIOPCIConfigDeviceID)))\n'
    '        return nullptr;     /* Turing and newer stay with the NVIDIA driver stack */\n')
open(dst, 'w').write(s)
print('wrote', dst)
