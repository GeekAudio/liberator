#!/usr/bin/env python3
"""amdgpu's upstream-bridge walks must end. Compiles FreeBSD's real pci_upstream_bridge() as shipped and as forked by
xkpi/fork_headers.py, and runs amdgpu's two loop shapes (partner bandwidth: `continue` past ATI parents; dGPU bandwidth:
no break) against stub PCI devices, with an iteration cap so a spin is reported instead of hanging the test.
  usage: test_upstream_bridge_walk.py <freebsd-src>
"""
import pathlib, subprocess, sys, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[1]
src = pathlib.Path(sys.argv[1])
pristine = (src / "sys/compat/linuxkpi/common/include/linux/pci.h").read_text()


def function(text, name):
    a = text.index("static inline " + ("bool\n" if name == "pci_is_root_bus" else "struct pci_dev *\n") + name + "(")
    return text[a:text.index("\n}\n", a) + 3]


with tempfile.TemporaryDirectory() as t:
    t = pathlib.Path(t)
    subprocess.run([sys.executable, str(ROOT / "xkpi/fork_headers.py"), str(src), str(t)], check=True, capture_output=True)
    forked = (t / "linux/pci.h").read_text()
    results = {}
    for label, text in (("pristine", pristine), ("forked", forked)):
        c = t / f"{label}.c"
        c.write_text(r'''
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
typedef struct dev { struct dev *parent; int pci; int vendor; int root_port; } *device_t;
struct pci_driver { bool isdrm; };
struct pci_bus { struct pci_dev *self; };
struct pci_dev { struct pci_bus *bus; int vendor; struct { device_t bsddev; } dev; struct pci_driver *pdrv; };
#define PCI_VENDOR_ID_ATI 0x1002
static device_t device_get_parent(device_t d) { return d ? d->parent : NULL; }
static bool is_pci_device(device_t d) { return d && d->pci; }
static struct pci_dev *lkpinew_pci_dev(device_t d) {
    struct pci_dev *p = calloc(1, sizeof *p); p->bus = calloc(1, sizeof *p->bus); p->vendor = d->vendor; p->dev.bsddev = d;
    p->bus->self = d->root_port ? NULL : p;   /* as linux_pci.c sets it: root ports sit on the root bus */
    return p;
}
''' + function(text, "pci_is_root_bus") + function(text, "pci_upstream_bridge") + r'''
/* amdgpu_device_partner_bandwidth: skip ATI parents */
static int walk_partner(struct pci_dev *g) { struct pci_dev *p = g; int n = 0;
    while ((p = pci_upstream_bridge(p))) { if (++n > 1000) return -1; if (p->vendor == PCI_VENDOR_ID_ATI) continue; break; }
    return n; }
/* amdgpu_device_gpu_bandwidth (dGPU): walks to the top, no break */
static int walk_top(struct pci_dev *g) { struct pci_dev *p = g; int n = 0;
    while ((p = pci_upstream_bridge(p))) { if (++n > 1000) return -1; }
    return n; }
static struct pci_dev *gpu(device_t top) {
    /* drmn -> vgapci -> (bus) -> top; the GPU itself is ATI and points at itself, as linux_pci.c leaves it */
    device_t bus = calloc(1, sizeof *bus), vga = calloc(1, sizeof *vga), drm = calloc(1, sizeof *drm);
    bus->parent = top; vga->parent = bus; drm->parent = vga; vga->pci = 1; vga->vendor = PCI_VENDOR_ID_ATI;
    struct pci_dev *g = calloc(1, sizeof *g); g->bus = calloc(1, sizeof *g->bus); g->vendor = PCI_VENDOR_ID_ATI;
    g->dev.bsddev = drm; g->pdrv = calloc(1, sizeof *g->pdrv); g->pdrv->isdrm = true; g->bus->self = g;
    return g; }
int main(void) {
    /* no PCI bridge found above the GPU (its parent is not a PCI device) */
    device_t host = calloc(1, sizeof *host);
    printf("nobridge %d %d\n", walk_partner(gpu(host)), walk_top(gpu(host)));
    /* Steam Deck shape: an AMD (0x1022) root port above the GPU */
    device_t rp = calloc(1, sizeof *rp); rp->pci = 1; rp->vendor = 0x1022; rp->root_port = 1;
    printf("rootport %d %d\n", walk_partner(gpu(rp)), walk_top(gpu(rp)));
    return 0; }
''')
        exe = t / label
        subprocess.run(["cc", "-w", "-o", str(exe), str(c)], check=True)
        out = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30).stdout.split("\n")
        results[label] = {l.split()[0]: tuple(int(x) for x in l.split()[1:]) for l in out if l}
fails = 0
def arm(name, ok, detail):
    global fails
    print(("ok   " if ok else "FAIL ") + name + f" ({detail})"); fails += not ok
p, f = results["pristine"], results["forked"]
arm("negative control: FreeBSD's header spins both amdgpu walks when no bridge is found", p["nobridge"] == (-1, -1), p["nobridge"])
arm("forked header: both walks end when no bridge is found", -1 not in f["nobridge"], f["nobridge"])
arm("forked header: the Steam Deck shape still finds its AMD root port", f["rootport"] == (1, 1), f["rootport"])
arm("the Steam Deck shape walked the same before (no change where it worked)", p["rootport"] == f["rootport"], p["rootport"])
sys.exit(1 if fails else 0)
