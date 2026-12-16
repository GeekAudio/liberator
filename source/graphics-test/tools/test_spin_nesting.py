#!/usr/bin/env python3
"""Spin mutexes must nest in the same interrupts-off count as critical sections (xkpi/bsdcompat/src/nmx_lock.c).
Compiles the lock functions of nmx_lock.c and the critical-section code of nmx_kernel.c, as committed at a git
revision (default: the working tree), against stubs that model xnu's interrupt flag. Locks A and B are taken and then
released in the order A, B (legal for Linux spinlocks): interrupts must stay off until B is released and come back on
afterwards. A revision where each lock keeps its own saved state must FAIL (negative control).
  usage: test_spin_nesting.py [rev]
"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
rev = sys.argv[1] if len(sys.argv) > 1 else None


def show(path):
    if rev:
        return subprocess.run(["git", "-C", str(ROOT), "show", f"{rev}:{path}"], capture_output=True, text=True, check=True).stdout
    return (ROOT / path).read_text()


def cut(text, a, b):
    i = text.index(a)
    return text[i:text.index(b, i)]


kern = cut(show("xkpi/bsdcompat/src/nmx_kernel.c"), "/*\n * Critical sections:", "int nmx_curcpu(void)")
lock = cut(show("xkpi/bsdcompat/src/nmx_lock.c"), "void nmx_mtx_lock(struct mtx *m)", "int nmx_mtx_owned")
HARNESS = r'''
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
typedef int boolean_t;
#define TRUE 1
#define FALSE 0
#define MAXCPU 64
#define NMX_LC_SPIN 1
#define LO_RECURSABLE 2
#define CUR_XNU ((uintptr_t)current_thread())
static int intr_on = 1;
static void *current_thread(void) { return (void *)0x1000; }
static int cpu_number(void) { return 0; }
static boolean_t ml_at_interrupt_context(void) { return FALSE; }
static boolean_t ml_set_interrupts_enabled(boolean_t e) { boolean_t w = intr_on; intr_on = e; return w; }
void nmx_critical_enter(void);
void nmx_critical_exit(void);
static int printf_said;
struct lo { int lo_class; int lo_flags; const char *lo_name; };
struct mtx { struct lo lock_object; void *mtx_lk; uintptr_t mtx_owner; int mtx_recurse; int mtx_saved_intr; };
static void mtx_check(const struct mtx *m) { (void)m; }
static void panic(const char *f, ...) { printf("panic: %s\n", f); }
static void lck_spin_lock(void *l) { (void)l; }
static void lck_spin_unlock(void *l) { (void)l; }
static int lck_spin_try_lock(void *l) { (void)l; return 1; }
static void lck_mtx_lock(void *l) { (void)l; }
static void lck_mtx_unlock(void *l) { (void)l; }
static int lck_mtx_try_lock(void *l) { (void)l; return 1; }
''' + "@KERN@\n@LOCK@" + r'''
int main(void)
{
    int fails = 0;
    static int token_a, token_b;
    struct mtx A = { { NMX_LC_SPIN, 0, "A" }, &token_a, 0, 0, 0 }, B = { { NMX_LC_SPIN, 0, "B" }, &token_b, 0, 0, 0 };
    nmx_mtx_lock(&A);
    nmx_mtx_lock(&B);
    nmx_mtx_unlock(&A);
    if (intr_on) { printf("FAIL interrupts came back while spin lock B was still held\n"); fails++; }
    else printf("ok   interrupts stay off until the last spin lock is released\n");
    nmx_mtx_unlock(&B);
    if (!intr_on) { printf("FAIL interrupts stayed off after both spin locks were released\n"); fails++; }
    else printf("ok   interrupts are back on after the last release\n");
    if (nmx_mtx_trylock(&A) != 1) { printf("FAIL trylock of a free spin lock\n"); fails++; }
    nmx_mtx_unlock(&A);
    if (!intr_on) { printf("FAIL a trylock/unlock pair left interrupts off\n"); fails++; }
    else printf("ok   a trylock and its unlock leave interrupts as they were\n");
    return fails;
}
'''
with tempfile.TemporaryDirectory() as t:
    c = pathlib.Path(t) / "c.c"
    c.write_text(HARNESS.replace("@KERN@", kern).replace("@LOCK@", lock))
    r = subprocess.run(["cc", "-w", "-o", f"{t}/c", str(c)], capture_output=True, text=True)
    if r.returncode:
        print("FAIL could not compile:\n" + r.stderr[:1200]); sys.exit(1)
    r = subprocess.run([f"{t}/c"], capture_output=True, text=True)
    print(r.stdout, end="")
print("PASS" if r.returncode == 0 else "FAILED")
sys.exit(r.returncode)
