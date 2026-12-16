#!/usr/bin/env python3
"""Per-thread and per-process records of the port (xkpi/bsdcompat/src/nmx_kernel.c), run on the host against a model
of xnu. xnu reuses the address of a dead process and the thread_t of a dead thread; a record found by that key alone
handed the new process the dead one's mm. Arms: a new process at a reused address gets a fresh record with its own
pid; a new thread with a reused thread_t gets a fresh record; the live thread's own record is still found again; the
dead records are unlinked but not freed. The code is cut out of the file at a git revision (default: working tree); a
revision that keys on the pointer alone must FAIL (negative control).
  usage: test_stale_records.py [rev]
"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
rev = sys.argv[1] if len(sys.argv) > 1 else None
REL = "xkpi/bsdcompat/src/nmx_kernel.c"
text = (subprocess.run(["git", "-C", str(ROOT), "show", f"{rev}:{REL}"], capture_output=True, text=True, check=True).stdout
        if rev else (ROOT / REL).read_text())
a = text.index("#define NMX_THREAD_BUCKETS 256")
b = text.index("void (*nmx_thread_release_hook)")
code = text[a:b]
HARNESS = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
typedef int pid_t;
typedef void *thread_t;
typedef int lwpid_t;
typedef int boolean_t;
#define PZERO 22
typedef struct lck_spin lck_spin_t;
struct proc { pid_t p_pid; char p_comm[32]; void *nmx_xnu; };
struct thread { void *td_xnu; struct proc *td_proc; int td_tid; int td_priority, td_base_pri, td_intr_nesting_level; void *td_lkpi_task; };
static int cur_pid = 100; static void *cur_proc_ptr = (void *)0xA000; static thread_t cur_thread = (thread_t)0xB000; static uint64_t cur_tid = 1;
static void lck_spin_lock(lck_spin_t *l) {} static void lck_spin_unlock(lck_spin_t *l) {}
static void *IOMallocZero(size_t n) { return calloc(1, n); }
static void IOFree(void *p, size_t n) { free(p); }
static pid_t proc_pid(void *p) { return cur_pid; }
static void proc_name(pid_t pid, char *b, int n) { snprintf(b, n, "p%d", pid); }
static void *current_proc(void) { return cur_proc_ptr; }
static thread_t current_thread(void) { return cur_thread; }
static uint64_t thread_tid(thread_t t) { return cur_tid; }
static boolean_t ml_at_interrupt_context(void) { return 0; }
static void panic(const char *f, ...) { printf("panic\n"); exit(2); }
static struct proc nmx_kernproc_rec_;
''' + code.replace("static struct proc nmx_kernproc_rec = ", "static struct proc nmx_kernproc_rec __attribute__((unused)) = ").replace("struct proc *proc0 = &nmx_kernproc_rec;", "") + r'''
int main(void)
{
    nmx_thread_lock = (lck_spin_t *)1;
    int created;
    /* process A (pid 100) and its first thread */
    struct proc *pa = nmx_curproc();
    struct thread *ta = nmx_thread_get(0, &created);
    int pid_a = pa->p_pid; void *rec_ta = ta;
    /* the same thread again: the same record */
    struct thread *ta2 = nmx_thread_get(0, &created);
    printf("same_thread_same_record=%d same_proc_same_record=%d\n", ta2 == ta, nmx_curproc() == pa);
    /* process A exits; process B is allocated at the same address with pid 200, its thread reuses the thread_t */
    cur_pid = 200; cur_tid = 2;
    struct proc *pb = nmx_curproc();
    struct thread *tb = nmx_thread_get(0, &created);
    printf("new_proc_fresh=%d new_pid=%d old_pid=%d\n", pb != pa, pb->p_pid, pid_a);
    printf("new_thread_fresh=%d new_thread_proc_is_new=%d created=%d\n", (void *)tb != rec_ta, tb->td_proc == pb, created);
    printf("old_thread_unlinked_not_freed=%d live=%d\n", ((struct thread *)rec_ta)->td_xnu == cur_thread, nmx_thread_count);
    /* and the new records are stable */
    printf("new_stable=%d\n", nmx_thread_get(0, &created) == tb && nmx_curproc() == pb);
    return 0;
}
'''
bad = 0


def check(name, ok):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name)


with tempfile.TemporaryDirectory() as td:
    d = pathlib.Path(td)
    (d / "t.c").write_text(HARNESS)
    r = subprocess.run(["cc", "-w", "-o", str(d / "t"), str(d / "t.c")], capture_output=True, text=True)
    if r.returncode:
        print("FAIL could not compile:\n" + r.stderr[:1500]); sys.exit(1)
    o = subprocess.run([str(d / "t")], capture_output=True, text=True).stdout
    got = dict(kv.split("=") for kv in o.split() if "=" in kv)
check("a thread asking twice gets the same record, and so does its process",
      got.get("same_thread_same_record") == "1" and got.get("same_proc_same_record") == "1")
check("a new process at a reused address gets a fresh record with its own pid",
      got.get("new_proc_fresh") == "1" and got.get("new_pid") == "200")
check("a new thread with a reused thread_t gets a fresh record that names the new process",
      got.get("new_thread_fresh") == "1" and got.get("new_thread_proc_is_new") == "1")
check("the dead thread's record is unlinked but still allocated, and the live count is one",
      got.get("old_thread_unlinked_not_freed") == "1" and got.get("live") == "1")
check("the new records are found again", got.get("new_stable") == "1")
print("PASS" if not bad else f"{bad} FAILED")
sys.exit(1 if bad else 0)
