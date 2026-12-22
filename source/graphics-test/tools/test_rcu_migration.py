#!/usr/bin/env python3
"""A reader that migrates between CPUs inside an RCU read section must end the section on the record it began on
(xkpi/override/src/linux_rcu.c, made by xkpi/fork_linux_rcu.py).
The read lock/unlock functions are cut out of the file at a git revision (default: working tree) and run against a model
of per-CPU epoch records. Arms: lock on CPU 0, unlock on CPU 1 leaves no record active; a nested section ends only at the
outermost unlock; two readers on two CPUs stay independent. LinuxKPI's stock file (sections ended on the unlocking CPU's
record) must FAIL: that is the negative control.
  usage: test_rcu_migration.py [rev | path to a linux_rcu.c]
"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
REL = "xkpi/override/src/linux_rcu.c"
rev = sys.argv[1] if len(sys.argv) > 1 else None
if rev and pathlib.Path(rev).is_file():
    text = pathlib.Path(rev).read_text()           # e.g. LinuxKPI's own linux_rcu.c
elif rev:
    text = subprocess.run(["git", "-C", str(ROOT), "show", f"{rev}:{REL}"], capture_output=True, text=True, check=True).stdout
else:
    text = (ROOT / REL).read_text()
a = text.index("void\nlinux_rcu_read_lock(unsigned type)")
b = text.index("bool\nlinux_rcu_read_lock_held")
funcs = text[a:b]
extra = ""
if "nmx_record_lock" in text:
    i = text.index("/* macOS port: always taken inside a critical section")
    extra = text[i:text.index("/*\n * Verify that", i)]
H = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <stdbool.h>
#include <sys/queue.h>
#define MPASS(x) ((void)0)
#define RCU_SKIP() 0
#define RCU_TYPE_MAX 2
#define unlikely(x) (x)
#define __unused
struct thread { int td_rcu_cpu[2]; };
struct task_struct;
struct task_struct { struct thread *task_thread; int rcu_recurse[2]; unsigned rcu_section[2]; TAILQ_ENTRY(task_struct) rcu_entry[2]; };
typedef struct { int active; } ck_epoch_record_t;
typedef struct { int unused; } ck_epoch_section_t;
struct linux_epoch_record { ck_epoch_record_t epoch_record; TAILQ_HEAD(, task_struct) ts_head; int cpuid; int type; volatile unsigned nmx_busy; };
static struct linux_epoch_record recs[4][2];
static int curcpu_;
#define DPCPU_GET(n) (recs[curcpu_][0].n ? recs[curcpu_][0] : recs[curcpu_][0])
#undef DPCPU_GET
#define linux_epoch_record_idx(t) (t)
static void critical_enter(void) {}
static void critical_exit(void) {}
static void sched_pin(void) {}
static void sched_unpin(void) {}
static void cpu_spinwait(void) {}
#define atomic_cmpset_acq_int(p, o, n) (*(p) == (o) ? (*(p) = (n), 1) : 0)
#define atomic_store_rel_int(p, v) (*(p) = (v))
static void ck_epoch_begin(ck_epoch_record_t *r, ck_epoch_section_t *s) { r->active++; }
static void ck_epoch_end(ck_epoch_record_t *r, ck_epoch_section_t *s) { r->active--; }
#define DPCPU_GET_REC(cpu, type) (&recs[cpu][type])
static struct task_struct *cur_task;
#define current cur_task
'''
H += extra
# the functions index the per-CPU record array through these macros
H += r'''
#define DPCPU_GET(x) (recs[curcpu_][type])
#define DPCPU_ID_GET(i, x) (recs[(i)][type])
''' + funcs + r'''
static struct thread th1, th2;
static struct task_struct t1, t2;
int main(void)
{
    for (int c = 0; c < 4; c++) for (int t = 0; t < 2; t++) { recs[c][t].cpuid = c; recs[c][t].type = t; TAILQ_INIT(&recs[c][t].ts_head); }
    t1.task_thread = &th1; t2.task_thread = &th2;
    cur_task = &t1; curcpu_ = 0;
    linux_rcu_read_lock(0);
    curcpu_ = 1;                                   /* the reader blocked and resumed on another CPU */
    linux_rcu_read_unlock(0);
    printf("cpu0_active=%d cpu1_active=%d\n", recs[0][0].epoch_record.active, recs[1][0].epoch_record.active);

    curcpu_ = 0;
    linux_rcu_read_lock(0); linux_rcu_read_lock(0);
    curcpu_ = 2;
    linux_rcu_read_unlock(0);
    int mid = recs[0][0].epoch_record.active;
    linux_rcu_read_unlock(0);
    printf("nested_mid=%d nested_end=%d\n", mid, recs[0][0].epoch_record.active);

    curcpu_ = 0; cur_task = &t1; linux_rcu_read_lock(1);
    curcpu_ = 3; cur_task = &t2; linux_rcu_read_lock(1);
    curcpu_ = 1; cur_task = &t1; linux_rcu_read_unlock(1);
    printf("other_reader_still_in=%d first_out=%d\n", recs[3][1].epoch_record.active, recs[0][1].epoch_record.active);
    cur_task = &t2; curcpu_ = 0; linux_rcu_read_unlock(1);
    printf("all_out=%d\n", recs[3][1].epoch_record.active == 0 && recs[0][1].epoch_record.active == 0);
    return 0;
}
'''
with tempfile.TemporaryDirectory() as td:
    d = pathlib.Path(td)
    (d / "t.c").write_text(H)
    r = subprocess.run(["cc", "-w", "-o", str(d / "t"), str(d / "t.c")], capture_output=True, text=True)
    if r.returncode:
        print("FAIL could not compile:\n" + r.stderr[:1500]); sys.exit(1)
    got = dict(kv.split("=") for kv in subprocess.run([str(d / "t")], capture_output=True, text=True).stdout.split())
bad = 0
def check(n, ok):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + n)
check("a reader that migrated from CPU 0 to CPU 1 leaves no record active", got["cpu0_active"] == "0" and got["cpu1_active"] == "0")
check("a nested section stays open until the outermost unlock, on the record it began on", got["nested_mid"] == "1" and got["nested_end"] == "0")
check("a second reader's section is not touched by the first one's migrated unlock", got["other_reader_still_in"] == "1" and got["first_out"] == "0")
check("both readers can end their sections", got["all_out"] == "1")
print("PASS" if not bad else f"{bad} FAILED")
sys.exit(1 if bad else 0)
