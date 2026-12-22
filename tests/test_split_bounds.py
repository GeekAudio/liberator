"""stock27/hook/a2x_split.c, a2x_split_derive: xnu's cs_blob describes the signature as csb_mem_size bytes starting at
csb_mem_kaddr + csb_mem_offset (bsd/kern/ubc_subr.c: blob_addr = kaddr + csb_mem_offset; upper_bound = lower_bound +
csb_mem_size). Every bound on what is read from the superblob is msize counted from it. The function (with the helpers
above it) is cut out of the kext source and compiled here against small stand-ins for the kernel calls it makes after the
bounds checks; the signature's last byte is the last byte of a page followed by an inaccessible one, so a read past the
signature stops the program. A review once read csb_mem_size as the whole allocation and subtracted the offset again:
every valid signature with an offset was then refused and no arm64 program started on macOS 27 (12-07).
"""
import os
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SPLIT = os.path.join(ROOT, "stock27", "hook", "a2x_split.c")

HARNESS = r"""
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <unistd.h>
typedef void *vnode_t; typedef int lck_mtx_t; typedef void *vfs_context_t; typedef uintptr_t vm_offset_t;
typedef size_t vm_size_t; typedef char *caddr_t;
#define UIO_READ 0
#define UIO_SYSSPACE 0
#define IO_NODELOCKED 0
static lck_mtx_t *a2x_split_mtx;
static uint8_t a2x_split_buf[16384];
static void romut(uint16_t z, void *e, vm_offset_t o, const void *s, vm_size_t n) { (void)z; (void)e; (void)o; (void)s; (void)n; }
static void (*a2x_split_romut)(uint16_t, void *, vm_offset_t, const void *, vm_size_t) = romut;
static void lck_mtx_lock(lck_mtx_t *m) { (void)m; }
static void lck_mtx_unlock(lck_mtx_t *m) { (void)m; }
static void *current_proc(void) { return 0; }
static vfs_context_t vfs_context_current(void) { return 0; }
static void *vfs_context_ucred(vfs_context_t c) { (void)c; return 0; }
static int vn_rdwr(int rw, vnode_t vp, caddr_t b, int len, off_t off, int seg, int fl, void *cr, int *resid, void *p)
{ (void)rw; (void)vp; (void)b; (void)len; (void)off; (void)seg; (void)fl; (void)cr; (void)p; *resid = len; return 1; }
DEFINES
FUNCTIONS
static void be32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
int main(int argc, char **argv) {
    uint64_t msize = 64, moff = strtoull(argv[1], 0, 0), claim = strtoull(argv[2], 0, 0);
    long pg = sysconf(_SC_PAGESIZE);
    uint8_t *m = mmap(0, 2 * pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (m == MAP_FAILED || mprotect(m + pg, pg, PROT_NONE)) return 2;
    uint8_t *kaddr = m + pg - moff - msize;                /* the signature (msize bytes at kaddr + moff) ends the page */
    uint8_t *sb = kaddr + moff;
    be32(sb, 0xfade0cc0u); be32(sb + 4, (uint32_t)claim);  /* the length the superblob claims */
    static uint8_t ht[64], b[0x100], ro[16];
    *(uint64_t *)(b + A2X_CSB_MEM_SIZE) = msize; *(uint64_t *)(b + A2X_CSB_MEM_OFFSET) = moff;
    *(const uint8_t **)(b + A2X_CSB_MEM_KADDR) = kaddr; *(const uint8_t **)(b + A2X_CSB_CD) = sb + 16;
    *(const uint8_t **)(b + A2X_CSB_HASHTYPE) = ht; *(uint8_t **)(b + A2X_CSB_RO_ADDR) = ro;
    printf("REASON %d\n", a2x_split_derive(0, b));
    return 0;
}
"""


@unittest.skipUnless(shutil.which("cc"), "no C compiler here")
class SplitBounds(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        src = open(SPLIT).read()
        a = src.index("#define A2X_CSB_RO_ADDR")
        defines = src[a:src.index("\n\n", a)]
        f = src.index("static uint32_t\na2x_be32")
        d = src.index("a2x_split_derive(vnode_t vp, uint8_t *b)")
        functions = src[f:src.index("\n}\n", d) + 3]
        cls.tmp = tempfile.mkdtemp()
        c = os.path.join(cls.tmp, "split.c")
        with open(c, "w") as fh:
            fh.write(HARNESS.replace("DEFINES", defines).replace("FUNCTIONS", functions))
        cls.exe = os.path.join(cls.tmp, "split")
        r = subprocess.run(["cc", "-w", "-O0", c, "-o", cls.exe], capture_output=True, text=True)
        if r.returncode:
            raise AssertionError("did not compile:\n" + r.stderr[-1500:])

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def derive(self, moff, claim):
        r = subprocess.run([self.exe, str(moff), str(claim)], capture_output=True, text=True, timeout=30)
        m = re.search(r"REASON (\d+)", r.stdout)
        return r.returncode, int(m.group(1)) if m else None

    def test_a_valid_signature_after_an_offset_reaches_the_code_directory_checks(self):
        # 64 bytes at kaddr + 32: whole and in bounds; the double-subtracted bound refused it with reason 4
        self.assertEqual(self.derive(32, 64), (0, 6))

    def test_a_superblob_claiming_more_than_csb_mem_size_is_refused_without_reading_past_it(self):
        self.assertEqual(self.derive(32, 128), (0, 4))

    def test_control_a_signature_at_offset_0_reaches_the_code_directory_checks(self):
        self.assertEqual(self.derive(0, 64), (0, 6))


if __name__ == "__main__":
    unittest.main()
