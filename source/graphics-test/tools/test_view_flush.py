#!/usr/bin/env python3
"""Ending a kernel view of a page must write a non-write-back page's cache lines out (xkpi/bsdcompat/src/nmx_page.c,
override/include/linux/{page,highmem}.h). The flush code is cut out of nmx_page.c as committed at a git revision
(default: the working tree) and run against a model of the page records and the cache: a write-combined page zeroed
through the kernel's write-back view must have its page flushed, a write-back page must not. The headers must route
clear_page and the kunmap family through it. A revision before the change must FAIL (negative control).
  usage: test_view_flush.py [rev]
"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
rev = sys.argv[1] if len(sys.argv) > 1 else None


def show(path):
    if rev:
        r = subprocess.run(["git", "-C", str(ROOT), "show", f"{rev}:{path}"], capture_output=True, text=True)
        return r.stdout if r.returncode == 0 else ""
    p = ROOT / path
    return p.read_text() if p.exists() else ""


src = show("xkpi/bsdcompat/src/nmx_page.c")
page_h, hm_h = show("xkpi/override/include/linux/page.h"), show("xkpi/override/include/linux/highmem.h")
bad = 0


def check(name, ok):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name)


HARNESS = r'''
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#define PAGE_SIZE 4096UL
#define VM_MEMATTR_WRITE_BACK 6
#define VM_MEMATTR_WRITE_COMBINING 1
typedef uintptr_t vm_offset_t;
typedef struct vm_page { struct { int pat_mode; } md; } *vm_page_t;
#define bzero(p, n) memset(p, 0, n)
static struct vm_page pages[2];                 /* page 0 write-back, page 1 write-combined */
static char mem[2 * 4096] __attribute__((aligned(4096)));
static int flushes[2];
static vm_page_t nmx_kva_to_page(const void *va)
{
    long i = ((const char *)va - mem) / 4096;
    return (i >= 0 && i < 2) ? &pages[i] : NULL;
}
static void pmap_invalidate_cache_range(vm_offset_t s, vm_offset_t e)
{
    flushes[(s - (vm_offset_t)mem) / 4096]++;
    if (e - s != 4096) flushes[0] += 100;      /* a flush must be exactly one page */
}
@CODE@
int main(void)
{
    pages[0].md.pat_mode = VM_MEMATTR_WRITE_BACK;
    pages[1].md.pat_mode = VM_MEMATTR_WRITE_COMBINING;
    nmx_clear_page(mem);
    nmx_clear_page(mem + 4096);
    printf("wb_flushes=%d wc_flushes=%d\n", flushes[0], flushes[1]);
    nmx_flush_view_if_not_wb(mem + 4096 + 123);          /* an address inside the page: the page is flushed */
    nmx_flush_view_if_not_wb(NULL);
    printf("wc_after_interior=%d\n", flushes[1]);
    return 0;
}
'''
a, b = "/* NMX-CACHE-FLUSH-BEGIN", "/* NMX-CACHE-FLUSH-END */"
if a not in src:
    check("the view-flush code exists in nmx_page.c", False)
else:
    code = src[src.index(a):src.index(b)]
    with tempfile.TemporaryDirectory() as td:
        d = pathlib.Path(td)
        (d / "t.c").write_text(HARNESS.replace("@CODE@", code))
        r = subprocess.run(["cc", "-w", "-o", str(d / "t"), str(d / "t.c")], capture_output=True, text=True)
        if r.returncode:
            check("the flush code compiles on the host: " + r.stderr.strip().splitlines()[-1], False)
        else:
            out = dict(kv.split("=") for kv in subprocess.run([str(d / "t")], capture_output=True, text=True).stdout.split())
            check("clear_page of a write-back page does not flush", out["wb_flushes"] == "0")
            check("clear_page of a write-combined page flushes exactly that page", out["wc_flushes"] == "1")
            check("a flush from an address inside the page flushes the whole page, and a null address is ignored",
                  out["wc_after_interior"] == "2")
check("the clear_page macro calls nmx_clear_page", "#define\tclear_page(_pa)\t\tnmx_clear_page(_pa)" in page_h)
check("kunmap, kunmap_atomic, kunmap_local and the page copies flush through the wrappers",
      all(w in hm_h for w in ("#define kunmap(page)", "#define kunmap_atomic(vaddr)", "#define kunmap_local(vaddr)",
                              "#define memcpy_from_page(", "#define memcpy_to_page(")))
print("PASS" if not bad else f"{bad} FAILED")
sys.exit(1 if bad else 0)
