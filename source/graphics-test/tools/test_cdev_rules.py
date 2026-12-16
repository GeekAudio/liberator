#!/usr/bin/env python3
"""Two rules of the DRM device-node glue (xkpi/override/src/nmx_linux_cdev.c), compiled and run on the host.
 1. nmx_mmap's argument check must accept a page-aligned offset and address (LinuxKPI's PAGE_MASK is the complement of
    the usual one, so a test written as 'x & PAGE_MASK' refused every aligned non-zero value).
 2. A wait ioctl that times out reports macOS's ETIME (101), not ETIMEDOUT (60); other ioctls keep ETIMEDOUT.
The code under test is cut out of the file as committed at a git revision (default: the working tree) and wrapped in a
harness. An older revision must FAIL: that is the negative control.
  usage: test_cdev_rules.py [rev]
"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
REL = "xkpi/override/src/nmx_linux_cdev.c"
rev = sys.argv[1] if len(sys.argv) > 1 else None
text = (subprocess.run(["git", "-C", str(ROOT), "show", f"{rev}:{REL}"], capture_output=True, text=True, check=True).stdout
        if rev else (ROOT / REL).read_text())


def cut(a, b):
    if a not in text or b not in text:
        return None
    i = text.index(a)
    return text[i:text.index(b, i)]


mmap_check = cut("    if ((req->flags & ~", "    struct linux_file *filp = o->fp->f_data;")   # ~NMX_DRM_MMAP_FIXED, written ~(uint32_t)NMX_DRM_MMAP_FIXED since 2.9
wait = cut("/* NMX-WAIT-ERRNO-BEGIN", "/* NMX-WAIT-ERRNO-END */")
bad = 0


def check(name, ok):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name)


HARNESS = r'''
#include <stdio.h>
#include <stdint.h>
#include <errno.h>
#define ETIMEDOUT_LKPI 60
#undef ETIMEDOUT
#define ETIMEDOUT 60
#define PAGE_SIZE 4096UL
#define PAGE_MASK (~(PAGE_SIZE - 1))          /* LinuxKPI's definition */
#define NMX_DRM_MMAP_FIXED 1
struct req { uint64_t flags, offset, size, addr; };
static int mmap_ok(struct req *req_)
{
    struct req *req = req_;
    uint64_t fixed = (req->flags & NMX_DRM_MMAP_FIXED) ? req->addr : 0;
    req->addr = 0;
%s
    return 1;
}
%s
int main(void)
{
    struct req a = { 0, 0x3000, 4096, 0 }, b = { 0, 0x3001, 4096, 0 }, c = { 0, 0, 4096, 0 };
    struct req d = { NMX_DRM_MMAP_FIXED, 0, 4096, 0x7000 }, e = { NMX_DRM_MMAP_FIXED, 0, 4096, 0x7008 };
    printf("aligned_offset=%%d unaligned_offset=%%d zero_offset=%%d aligned_fixed=%%d unaligned_fixed=%%d\n",
           mmap_ok(&a), mmap_ok(&b), mmap_ok(&c), mmap_ok(&d), mmap_ok(&e));
#ifdef WAIT
    printf("syncobj_wait=%%d xe_wait=%%d i915_wait=%%d other_ioctl=%%d other_errno=%%d\n",
           nmx_wait_errno(('d' << 8) | 0xC3, 60), nmx_wait_errno(('d' << 8) | 0x4a, 60),
           nmx_wait_errno(('d' << 8) | 0x6c, 60), nmx_wait_errno(('d' << 8) | 0x4b, 60),
           nmx_wait_errno(('d' << 8) | 0xC3, 5));
#endif
    return 0;
}
'''


def run(define):
    with tempfile.TemporaryDirectory() as td:
        src = pathlib.Path(td) / "t.c"
        src.write_text(HARNESS % (mmap_check, wait or ""))
        r = subprocess.run(["cc", "-w", define, "-o", f"{td}/t", str(src)], capture_output=True, text=True)
        if r.returncode:
            return None, r.stderr.strip().splitlines()[-1]
        return subprocess.run([f"{td}/t"], capture_output=True, text=True).stdout, ""


if mmap_check is None:
    check("the mmap argument check is found in the source", False)
else:
    out, err = run("-DX")
    got = dict(kv.split("=") for kv in (out or "").split()) if out else {}
    check("a page-aligned, non-zero offset is accepted", got.get("aligned_offset") == "1")
    check("an offset that is not page aligned is refused", got.get("unaligned_offset") == "22")
    check("offset zero is accepted", got.get("zero_offset") == "1")
    check("a page-aligned fixed address is accepted", got.get("aligned_fixed") == "1")
    check("a fixed address that is not page aligned is refused", got.get("unaligned_fixed") == "22")
if wait is None:
    check("a timed-out wait ioctl is translated (the translation exists)", False)
else:
    out, err = run("-DWAIT")
    got = dict(kv.split("=") for kv in (out or "").split()) if out else {}
    check("a timed-out syncobj wait reports macOS ETIME (101)", got.get("syncobj_wait") == "101")
    check("a timed-out xe user-fence wait reports ETIME", got.get("xe_wait") == "101")
    check("a timed-out i915 GEM wait reports ETIME", got.get("i915_wait") == "101")
    check("a timeout from an ioctl that is not a wait stays ETIMEDOUT (60)", got.get("other_ioctl") == "60")
    check("a wait that fails for another reason keeps its errno", got.get("other_errno") == "5")
print("PASS" if not bad else f"{bad} FAILED")
sys.exit(1 if bad else 0)
