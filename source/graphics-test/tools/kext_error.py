#!/usr/bin/env python3
"""Names a kext load error from kmutil, kextload or the system log.

  kext_error.py -603946985       ->  0xdc008017  kOSKextReturnStartStopError
  kext_error.py 0xdc008017

The codes are libkern's OSKextLib.h (system 0x37, subsystem 2, code in the low 14 bits). A support report that quotes
"start/stop routine failed" with this number is a module start failure: the kext was found, linked and its dependencies
loaded, and then its start routine returned an error before any device was offered to it.
"""
import sys

BASE = 0xDC008000
NAMES = ["", "InternalError", "NoMemory", "NoResources", "NotPrivileged", "InvalidArgument", "NotFound", "BadData",
         "Serialization", "Unsupported", "Disabled", "NotAKext", "Validation", "Authentication", "Dependencies",
         "ArchNotFound", "Cache", "Deferred", "BootLevel", "NotLoadable", "LoadedVersionDiffers", "DependencyLoadError",
         "LinkError", "StartStopError", "InUse", "Timeout", "Stopping", "SystemPolicy", "KCLoadFailure",
         "KCLoadFailureSystemKC", "KCLoadFailureAuxKC"]
HINTS = {
    0x13: "the kext cannot be loaded now (not in the collection, or an earlier failure is cached): rebuild the "
          "auxiliary collection and restart",
    0x14: "another version of this kext is already loaded: restart before loading a new copy",
    0x15: "a library the kext needs would not load: kmutil showloaded --list-only for the missing one",
    0x16: "a symbol the kext needs is missing on this macOS: the kext was built for another macOS",
    0x17: "the kext's start routine failed. NMXGPU's own start only allocates two locks, so look for a copy of the kext "
          "(or of NMXAccel) already loaded under another version, and read the kernel log around the load: "
          "log show --last 5m --predicate 'sender == \"kernel\"' | grep -i nullmoth",
    0x1b: "system policy refused it: approve the extension in System Settings, or the Mac is not allowing kernel "
          "extensions",
}


def decode(value):
    v = value & 0xFFFFFFFF
    if (v & 0xFFFFC000) != BASE:
        return v, None, None
    code = v & 0x3FFF
    name = "kOSKextReturn" + NAMES[code] if code < len(NAMES) else f"kOSKextReturn?{code}"
    return v, name, HINTS.get(code)


def main():
    for a in sys.argv[1:]:
        v, name, hint = decode(int(a, 0))
        print(f"{a}: 0x{v:08x} " + (name or "not a libkern kext error"))
        if hint:
            print("  " + hint)


if __name__ == "__main__":
    main()
