#!/usr/bin/env python3
"""Rules of the macOS glue under the xe/amdgpu/i915 port that need IOKit or the kernel and so cannot run on the host.
Each arm cuts the code out of the file as committed at a git revision (default: the working tree), and either runs the
logic it can (is_pci_device) or checks the structure that carries the rule. The build host compiles every file
(tools/build_check_glue.sh); these arms are the host-side half. An older revision must FAIL (negative control).
  usage: test_port_glue.py [rev]
"""
import pathlib, re, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
rev = sys.argv[1] if len(sys.argv) > 1 else None
bad = 0


def show(path):
    if rev:
        r = subprocess.run(["git", "-C", str(ROOT), "show", f"{rev}:{path}"], capture_output=True, text=True)
        return r.stdout if r.returncode == 0 else ""
    p = ROOT / path
    return p.read_text() if p.exists() else ""


def check(name, ok):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name)


bus = show("xkpi/bsdcompat/src/nmx_bus.c")
m = re.search(r"bool is_pci_device\(device_t dev\)\n?\{?.*?\n\}|bool is_pci_device\(device_t dev\) \{[^\n]*\}", bus, re.S)
fn = m.group(0) if m else ""
H = r'''
#include <stdio.h>
#include <stddef.h>
#include <stdbool.h>
typedef struct nmx_device *device_t;
struct nmx_device { int is_pci; struct nmx_device *parent; void *ivars; };
''' + fn + r'''
int main(void)
{
    int shared;
    struct nmx_device fn_ = { 1, NULL, &shared };
    struct nmx_device drm_child = { 0, &fn_, &shared };         /* shares the function's ivars */
    struct nmx_device other_child = { 0, &fn_, NULL };          /* a child with ivars of its own */
    struct nmx_device orphan = { 0, NULL, NULL };
    printf("function=%d drm_child=%d other_child=%d orphan=%d null=%d\n", is_pci_device(&fn_), is_pci_device(&drm_child),
           is_pci_device(&other_child), is_pci_device(&orphan), is_pci_device(NULL));
    return 0;
}
'''
with tempfile.TemporaryDirectory() as td:
    d = pathlib.Path(td)
    (d / "t.c").write_text(H)
    r = subprocess.run(["cc", "-w", "-o", str(d / "t"), str(d / "t.c")], capture_output=True, text=True)
    out = dict(kv.split("=") for kv in subprocess.run([str(d / "t")], capture_output=True, text=True).stdout.split()) if r.returncode == 0 else {}
check("a PCI function is a PCI device", out.get("function") == "1")
check("a driver instance that shares the function's ivars (a DRM child) is a PCI device", out.get("drm_child") == "1")
check("a child with ivars of its own is not", out.get("other_child") == "0" and out.get("orphan") == "0" and out.get("null") == "0")

mm, pci, kext, vm = (show("xkpi/xnu/nmx_mm.cpp"), show("xkpi/xnu/nmx_pci.cpp"), show("xkpi/xnu/nmx_kext.cpp"),
                     show("xkpi/xnu/nmx_vm.cpp"))
wire = mm[mm.find('extern "C" int nmx_xnu_user_wire'):mm.find('extern "C" void nmx_xnu_user_unwire')] if mm else ""
copy = mm[mm.find('extern "C" int nmx_xnu_mm_copy'):mm.find('extern "C" int nmx_xnu_user_wire')] if mm else ""
check("a user range wired for writing falls back to a read-only wiring when the task may only read it",
      "pr != kIOReturnSuccess && write" in wire and wire.count("kIODirectionOut, task") >= 1)
check("a copy into a user range does not fall back (it would write where it may not)", "kIODirectionOut, task" not in copy)
msi = pci[pci.find('extern "C" int nmx_xnu_pci_msi_count'):pci.find('extern "C" int nmx_xnu_pci_irq_setup')] if pci else ""
check("MSI is requested only when the function has no legacy interrupt line and has the MSI capability",
      "configureInterrupts(kIOInterruptTypePCIMessaged" in msi and "interrupt_index(d, -1) < 0" in msi
      and "kIOPCIMSICapability" in msi)
ps = kext[kext.find("IOReturn NMXGPU::setPowerState"):kext.find("void NMXGPU::systemWillShutdown")] if kext else ""
check("a power-on is forwarded as a resume only after this driver suspended the device",
      "on == suspended_" in ps and "suspended_ = !on" in ps)
check("the suspended flag starts false", "suspended_ = false;" in kext)
check("a kernel mapping of pages spanning several physical runs joins one descriptor per run",
      "IOMultiMemoryDescriptor::withDescriptors" in vm and "withAddressRanges(&ranges[made], 1" in vm)
print("PASS" if not bad else f"{bad} FAILED")
sys.exit(1 if bad else 0)
