#!/usr/bin/env python3
"""Critical sections must restore each THREAD's interrupt state. Compiles the critical-section code from
xkpi/bsdcompat/src/nmx_kernel.c, as committed at a git revision and as in the working tree, against stubs for
current_thread / cpu_number / ml_set_interrupts_enabled that model xnu: interrupt state is saved per thread across a
switch. Thread A enters a section (as every spin_lock does through sched_pin) and blocks on a mutex; thread B then
runs on the same CPU with interrupts on, enters and leaves a section, and must come out with interrupts on.
  usage: test_critical_per_thread.py [old-rev]     (old-rev must FAIL the arm: the negative control)
"""
import pathlib, subprocess, sys, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[1]
REL = "xkpi/bsdcompat/src/nmx_kernel.c"
old_rev = sys.argv[1] if len(sys.argv) > 1 else None


def section(text):
    a = text.index("/*\n * Critical sections:")
    b = text.index("int nmx_curcpu(void)", a)
    return text[a:b]


HARNESS = r'''
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
typedef int boolean_t;
#define TRUE 1
#define FALSE 0
#define MAXCPU 64
static int if_on[3] = {1, 1, 1};    /* per-thread interrupt flag, as xnu saves it across a switch */
static int cur = 0, cpu = 0;
static void *threads[3] = {(void *)0x1000, (void *)0x2000, (void *)0x3000};
static void *current_thread(void) { return threads[cur]; }
static int cpu_number(void) { return cpu; }
static boolean_t ml_at_interrupt_context(void) { return FALSE; }
static boolean_t ml_set_interrupts_enabled(boolean_t e) { boolean_t w = if_on[cur]; if_on[cur] = e; return w; }
''' + "%s" + r'''
int main(void) {
    int fails = 0;
    /* A: spin_lock -> sched_pin, then blocks on a contended mutex inside the section */
    cur = 0; nmx_critical_enter();
    /* B runs on the same CPU with interrupts on: a pin and an unpin, as a spin_lock/spin_unlock pair does */
    cur = 1; nmx_critical_enter(); nmx_critical_exit();
    if (!if_on[1]) { printf("FAIL B left a section with interrupts OFF\n"); fails++; }
    else printf("ok   B left a section with interrupts on\n");
    /* A resumes, on another CPU, and leaves: its own state (on) comes back */
    cur = 0; cpu = 3; nmx_critical_exit();
    if (!if_on[0]) { printf("FAIL A did not get its interrupts back\n"); fails++; }
    else printf("ok   A got its interrupts back after blocking and moving CPU\n");
    /* nesting on one thread: the inner exit keeps interrupts off, the outer exit restores */
    cur = 2; nmx_critical_enter(); nmx_critical_enter(); nmx_critical_exit();
    int inner_off = !if_on[2]; nmx_critical_exit();
    if (!inner_off || !if_on[2]) { printf("FAIL nesting (inner off %d, after outer %d)\n", inner_off, if_on[2]); fails++; }
    else printf("ok   nesting keeps interrupts off until the outer exit\n");
    return fails;
}
'''


def run(label, text):
    with tempfile.TemporaryDirectory() as t:
        c = pathlib.Path(t) / "c.c"
        c.write_text(HARNESS.replace("%s", section(text)))
        exe = pathlib.Path(t) / "c"
        subprocess.run(["cc", "-w", "-o", str(exe), str(c)], check=True)
        r = subprocess.run([str(exe)], capture_output=True, text=True)
        print(f"-- {label}\n{r.stdout}", end="")
        return r.returncode


now = run("working tree", (ROOT / REL).read_text())
ok = now == 0
if old_rev:
    old = subprocess.run(["git", "-C", str(ROOT), "show", f"{old_rev}:{REL}"], capture_output=True, text=True, check=True).stdout
    fired = run(f"{old_rev} (negative control)", old) != 0
    print("negative control FIRES" if fired else "negative control did NOT fire - the test cannot see the bug")
    ok = ok and fired
print("PASS" if ok else "FAIL")
sys.exit(0 if ok else 1)
