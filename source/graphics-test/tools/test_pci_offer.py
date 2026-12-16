#!/usr/bin/env python3
"""An Intel iGPU that i915 and xe both list must be taken by the driver it is offered to.

Compiles linux_pci_find() and linux_pci_probe() out of xkpi/override/src/linux_pci.c as committed (and, with --old, out
of the revision before the fix) against stub PCI devices and two overlapping id tables. The pci_drivers list is built as
LinuxKPI builds it: a registered driver goes to the head, so xe, which registers last, is searched first.
Field reports this covers: Alder Lake-P 46A6, Tiger Lake 9A60, Rocket Lake 4C8A and Arrow Lake 7D51 all ended in
"no driver took 8086:xxxx" with no other line, because the old search answered "xe" for i915's offer.

  usage: test_pci_offer.py            (prints each arm; exit 1 on any failure)
         test_pci_offer.py --old      (runs the same arms on the revision before the fix; expected to FAIL)
"""
import pathlib, re, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
REL = "xkpi/override/src/linux_pci.c"
OLD_REV = "f0e6215^"


def function(text, name):
    m = re.search(r"^(?:static )?(?:struct pci_driver \*|int)\n" + name + r"\(", text, re.M)
    assert m, name
    end = text.index("\n}\n", m.start()) + 3
    return text[m.start():end]


def source(old):
    if not old:
        return (ROOT / REL).read_text()
    return subprocess.run(["git", "-C", str(ROOT), "show", f"{OLD_REV}:{REL}"], check=True, capture_output=True,
                          text=True).stdout


HARNESS = r'''
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <errno.h>
#define PCI_ANY_ID 0xffff
#define BUS_PROBE_DEFAULT (-20)
#define spin_lock(x) ((void)0)
#define spin_unlock(x) ((void)0)
struct pci_device_id { uint32_t vendor, device, subvendor, subdevice; unsigned long driver_data; };
typedef struct { const char *name; } driver_t;
typedef struct { uint16_t vendor, device; driver_t *driver; } *device_t;
struct pci_driver { struct pci_driver *next; const char *name; driver_t bsddriver; const struct pci_device_id *id_table;
                    int bsd_probe_return; };
static struct pci_driver *pci_drivers;       /* head insertion, as list_add does */
static int pci_lock;
#define list_for_each_entry(p, head, member) for ((p) = *(head); (p); (p) = (p)->next)
static uint16_t pci_get_vendor(device_t d) { return d->vendor; }
static uint16_t pci_get_device(device_t d) { return d->device; }
static uint16_t pci_get_subvendor(device_t d) { (void)d; return 0x1234; }
static uint16_t pci_get_subdevice(device_t d) { (void)d; return 0x5678; }
static driver_t *device_get_driver(device_t d) { return d->driver; }
static void device_set_desc(device_t d, const char *s) { (void)d; (void)s; }
static uint16_t nmx_pci_driver_vendor(driver_t *d) { (void)d; return 0; }
#define printf(...) ((void)0)
#define node next
@@FIND@@
@@PROBE@@
#undef printf
#undef node
#define PCI_DEVICE(v, d) { (v), (d), PCI_ANY_ID, PCI_ANY_ID, 0 }
/* the ids the field reports named, in the tables of both drivers as Linux 6.14 lists them */
static const struct pci_device_id i915_ids[] = { PCI_DEVICE(0x8086, 0x46a6), PCI_DEVICE(0x8086, 0x9a60),
    PCI_DEVICE(0x8086, 0x4c8a), PCI_DEVICE(0x8086, 0x7d51), PCI_DEVICE(0x8086, 0x7d55), { 0 } };
static const struct pci_device_id xe_ids[] = { PCI_DEVICE(0x8086, 0x46a6), PCI_DEVICE(0x8086, 0x9a60),
    PCI_DEVICE(0x8086, 0x4c8a), PCI_DEVICE(0x8086, 0x7d51), PCI_DEVICE(0x8086, 0x64a0), PCI_DEVICE(0x8086, 0xe20b),
    { 0 } };
static const struct pci_device_id amd_ids[] = { { 0x1002, PCI_ANY_ID, PCI_ANY_ID, PCI_ANY_ID, 0 }, { 0 } };
static struct pci_driver amd = { .name = "amdgpu", .bsddriver = { "drmn" }, .id_table = amd_ids };
static struct pci_driver i915 = { .name = "i915", .bsddriver = { "drmn" }, .id_table = i915_ids };
static struct pci_driver xe = { .name = "xe", .bsddriver = { "xe" }, .id_table = xe_ids };
static void reg(struct pci_driver *p) { p->next = pci_drivers; pci_drivers = p; }
static const char *offer(uint16_t vendor, uint16_t dev, struct pci_driver *to) {
    struct { uint16_t vendor, device; driver_t *driver; } x = { vendor, dev, &to->bsddriver };
    int r = linux_pci_probe((device_t)&x);
    return r == ENXIO ? "refused" : "taken";
}
int main(void) {
    reg(&amd); reg(&i915); reg(&xe);          /* registration order of the kext: amdgpu, i915, xe */
    static const struct { uint16_t id; const char *name; } gpus[] = { { 0x46a6, "Alder Lake-P 46A6" },
        { 0x9a60, "Tiger Lake 9A60" }, { 0x4c8a, "Rocket Lake 4C8A" }, { 0x7d51, "Arrow Lake 7D51" } };
    for (unsigned i = 0; i < sizeof gpus / sizeof *gpus; i++)
        printf_("i915 offer %s=%s\n", gpus[i].name, offer(0x8086, gpus[i].id, &i915));
    for (unsigned i = 0; i < sizeof gpus / sizeof *gpus; i++)
        printf_("xe offer %s=%s\n", gpus[i].name, offer(0x8086, gpus[i].id, &xe));
    printf_("i915 offer Lunar Lake 64A0=%s\n", offer(0x8086, 0x64a0, &i915));
    printf_("xe offer Lunar Lake 64A0=%s\n", offer(0x8086, 0x64a0, &xe));
    printf_("amdgpu offer RX 9060 XT=%s\n", offer(0x1002, 0x7590, &amd));
    printf_("i915 offer RX 9060 XT=%s\n", offer(0x1002, 0x7590, &i915));
    return 0;
}
'''


def run(old):
    text = source(old)
    c = HARNESS.replace("@@FIND@@", function(text, "linux_pci_find")).replace("@@PROBE@@", function(text, "linux_pci_probe"))
    c = c.replace("printf_(", "fprintf(stdout, ")
    with tempfile.TemporaryDirectory() as t:
        src = pathlib.Path(t) / "t.c"
        src.write_text(c)
        r = subprocess.run(["cc", "-std=gnu11", "-w", "-o", str(pathlib.Path(t) / "t"), str(src)], capture_output=True,
                           text=True)
        if r.returncode:
            sys.exit("compile failed:\n" + r.stderr[:3000])
        out = subprocess.run([str(pathlib.Path(t) / "t")], capture_output=True, text=True, check=True).stdout
    return dict(line.strip().rsplit("=", 1) for line in out.splitlines() if "=" in line)


ARMS = [
    ("i915 is given the Alder Lake-P iGPU although xe lists it too and registered last", "i915 offer Alder Lake-P 46A6", "taken"),
    ("i915 is given the Tiger Lake iGPU although xe lists it too", "i915 offer Tiger Lake 9A60", "taken"),
    ("i915 is given the Rocket Lake iGPU although xe lists it too", "i915 offer Rocket Lake 4C8A", "taken"),
    ("i915 is given the Arrow Lake iGPU although xe lists it too", "i915 offer Arrow Lake 7D51", "taken"),
    ("xe is still offered, and takes, an id in its own table", "xe offer Arrow Lake 7D51", "taken"),
    ("xe takes Lunar Lake, which only it lists", "xe offer Lunar Lake 64A0", "taken"),
    ("i915 refuses Lunar Lake, which is not in its table", "i915 offer Lunar Lake 64A0", "refused"),
    ("amdgpu takes any AMD display device through its wildcard row", "amdgpu offer RX 9060 XT", "taken"),
    ("i915 does not take an AMD card", "i915 offer RX 9060 XT", "refused"),
]


def main():
    old = "--old" in sys.argv
    got = run(old)
    bad = 0
    for name, key, want in ARMS:
        ok = got.get(key) == want
        bad += not ok
        print(("ok   " if ok else "FAIL ") + name + f"  [{key}: {got.get(key)}]")
    print(f"{'old revision' if old else 'current'}: {len(ARMS) - bad} passed, {bad} failed")
    sys.exit(1 if bad else 0)


main()
