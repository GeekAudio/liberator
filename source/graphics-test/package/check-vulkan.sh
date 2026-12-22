#!/bin/bash
# check-vulkan.sh [userland-dir]: after the AMD/Intel userland is installed, proves that the Vulkan loader there finds the
# drivers it is meant to use. Exit 0 only when the loader starts, every ICD manifest names a library that exists, and at
# least one RADV (vendor 0x1002) or ANV (vendor 0x8086) device is enumerated; prints one line per device.
#   NMX_VKCHECK_DEVICES="1002:73bf,8086:9a49"  replaces the enumeration (used by the package test only)
set -u
U=${1:-/Library/NullMoth/gpu-userland}
fail() { echo "FAIL: $*" >&2; exit 1; }
[ -d "$U" ] || fail "no userland at $U"
LOADER=$U/libvulkan.1.dylib
ICDS=$(ls "$U"/radeon_icd.json "$U"/intel_icd.json 2>/dev/null)
[ -n "$ICDS" ] || fail "no Vulkan ICD manifest (radeon_icd.json, intel_icd.json) in $U"
for j in $ICDS; do
  lib=$(/usr/bin/python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["ICD"]["library_path"])' "$j" 2>/dev/null) \
    || fail "$j is not a valid ICD manifest"
  case "$lib" in /*) path=$lib;; *) path=$(dirname "$j")/$lib;; esac
  [ -f "$path" ] || fail "$j names $lib, which does not exist"
done
if [ -z "${NMX_VKCHECK_DEVICES:-}" ]; then
  [ -f "$LOADER" ] || fail "no Vulkan loader at $LOADER"
  NMX_VKCHECK_DEVICES=$(VK_DRIVER_FILES=$(echo $ICDS | tr ' ' ':') /usr/bin/python3 - "$LOADER" <<'PY'
import ctypes, sys
L = ctypes.CDLL(sys.argv[1])
class AppInfo(ctypes.Structure):
    _fields_ = [("sType", ctypes.c_int), ("pNext", ctypes.c_void_p), ("n", ctypes.c_char_p), ("v", ctypes.c_uint32),
                ("en", ctypes.c_char_p), ("ev", ctypes.c_uint32), ("api", ctypes.c_uint32)]
class Inst(ctypes.Structure):
    _fields_ = [("sType", ctypes.c_int), ("pNext", ctypes.c_void_p), ("flags", ctypes.c_uint32), ("app", ctypes.c_void_p),
                ("nl", ctypes.c_uint32), ("l", ctypes.c_void_p), ("ne", ctypes.c_uint32), ("e", ctypes.c_void_p)]
app = AppInfo(0, None, b"nmx-vkcheck", 1, b"", 0, (1 << 22) | (1 << 12))
ci = Inst(1, None, 0, ctypes.cast(ctypes.pointer(app), ctypes.c_void_p), 0, None, 0, None)
inst = ctypes.c_void_p()
if L.vkCreateInstance(ctypes.byref(ci), None, ctypes.byref(inst)) != 0:
    sys.exit(2)
n = ctypes.c_uint32(0)
L.vkEnumeratePhysicalDevices(inst, ctypes.byref(n), None)
devs = (ctypes.c_void_p * max(n.value, 1))()
L.vkEnumeratePhysicalDevices(inst, ctypes.byref(n), devs)
out = []
for i in range(n.value):
    props = ctypes.create_string_buffer(1024)       # VkPhysicalDeviceProperties: apiVersion, driverVersion, vendorID, deviceID
    L.vkGetPhysicalDeviceProperties(ctypes.c_void_p(devs[i]), props)
    v, d = int.from_bytes(props.raw[8:12], "little"), int.from_bytes(props.raw[12:16], "little")
    out.append("%04x:%04x" % (v, d))
print(",".join(out))
PY
  ) || fail "the Vulkan loader at $LOADER did not start or found no device"
fi
found=0
IFS=,
for d in $NMX_VKCHECK_DEVICES; do
  case "$d" in
    1002:*) echo "RADV device $d"; found=1;;
    8086:*) echo "ANV device $d"; found=1;;
    *) echo "other device $d";;
  esac
done
[ $found = 1 ] || fail "the loader sees no AMD or Intel device"
echo "OK"
