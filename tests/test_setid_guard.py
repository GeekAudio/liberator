"""The 27 exec hook runs set-id programs (sudo, su, login, ...) through a2xdispatch and a2xhost with the program's
effective IDs but the caller's environment and path. Both must apply a2x_setid.h before anything reads the
environment: the caller's knobs (A2X_CACHESET, DYLD_*, lab switches) are dropped, and only a root-owned program in
root-owned folders runs, by its resolved path. The C arms (source/interp/tests_setid/setid_selftest.c) run when a
compiler is present; the wiring arms below always run."""
import os
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
INTERP = os.path.join(ROOT, "source", "interp")


def read(name):
    with open(os.path.join(INTERP, name), encoding="utf-8") as fh:
        return fh.read()


class SetidGuard(unittest.TestCase):
    def test_host_main_runs_the_guard_before_anything_else(self):
        host = read("host.c")
        m = re.search(r"int main\(int argc, char \*\*argv, char \*\*envp\) \{\n(.*?)\n", host)
        self.assertIsNotNone(m)
        self.assertEqual(m.group(1).strip(), "a2x_setid_guard(argc, argv);")
        g = host[host.index("static void a2x_setid_guard"):host.index("int main(int argc, char **argv, char **envp)")]
        for need in ("a2x_setid_process()", "a2x_setid_choose_guest(argc, argv, rp)", "_exit(126)"):
            self.assertIn(need, g)

    def test_dispatcher_validates_the_guest_before_it_sets_anything(self):
        d = read("a2xdispatch.c")
        main = d[d.index("int main(int argc, char **argv) {"):]
        self.assertLess(main.index("a2x_setid_choose_guest(argc, argv, guest_rp)"), main.index('setenv("CFProcessPath"'))
        self.assertLess(main.index("a2x_setid_choose_guest(argc, argv, guest_rp)"), main.index('setenv("A2X_GUEST"'))
        # set-id: the host is given the kernel's shape and no A2X_GUEST (it trusts no variable)
        self.assertIn('if (setid) { unsetenv("A2X_GUEST"); execv(host, argv); }', main)

    def test_negative_control_a_main_without_the_guard_fails_the_wiring_arm(self):
        host = read("host.c").replace("    a2x_setid_guard(argc, argv);\n", "", 1)
        m = re.search(r"int main\(int argc, char \*\*argv, char \*\*envp\) \{\n(.*?)\n", host)
        self.assertNotEqual(m.group(1).strip(), "a2x_setid_guard(argc, argv);")

    @unittest.skipUnless(shutil.which("cc"), "no C compiler here")
    def test_c_arms(self):
        with tempfile.TemporaryDirectory() as t:
            exe = os.path.join(t, "setid_selftest")
            subprocess.run(["cc", "-Wall", "-Werror", "-O1", os.path.join(INTERP, "tests_setid", "setid_selftest.c"), "-o", exe],
                           check=True, capture_output=True)
            r = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout[-800:])
            self.assertIn("0 failed", r.stdout)


# ---- the set-id launch, run as the real code: the guard cut out of host.c, a2xpre.c whole, and a64slot.c's map file
# opener, each compiled here with stand-ins for the process IDs (the test is not root and needs no macOS 27). ----
FAKE_IDS = r"""
#include <sys/types.h>
#include <stdlib.h>
static uid_t f_id(const char *n, uid_t d) { const char *v = getenv(n); return v ? (uid_t)atoi(v) : d; }
uid_t f_getuid(void) { return f_id("H_RUID", 501); }
uid_t f_geteuid(void) { return f_id("H_EUID", 0); }
gid_t f_getgid(void) { return (gid_t)f_id("H_RGID", 20); }
gid_t f_getegid(void) { return (gid_t)f_id("H_EGID", 20); }
int f_issetugid(void) { return (int)f_id("H_SUGID", 1); }
"""
RENAME = ["-Dgetuid=f_getuid", "-Dgeteuid=f_geteuid", "-Dgetgid=f_getgid", "-Dgetegid=f_getegid", "-Dissetugid=f_issetugid"]
SETID = {"H_RUID": "501", "H_EUID": "0", "H_SUGID": "1"}           # an ordinary user running a setuid-root program
NOT_SETID = {"H_RUID": "501", "H_EUID": "501", "H_SUGID": "0"}
CALLER = {"A2X_GUEST": "/bin/bash", "A2X_ARGV_SHIFT": "1", "SLOT_MAPFILE": "", "SLOT_DUMP_SKILL": "/private/tmp/x",
          "ARM2X86_SLOTS": "1", "A2X_RBFB": "1", "NVMTL_PLUGIN": "/private/tmp/p", "MallocStackLogging": "1", "KEEP_ME": "1"}


def cut(text, start, end="\n}\n"):
    a = text.index(start)
    return text[a:text.index(end, a) + len(end)]


def build(tmp, name, body, extra=()):
    src = os.path.join(tmp, name + ".c")
    with open(src, "w") as fh:
        fh.write(body)
    exe = os.path.join(tmp, name)
    r = subprocess.run(["cc", "-w", "-O0", "-I", INTERP, *RENAME, *extra, src, "-o", exe], capture_output=True, text=True)
    if r.returncode:
        raise AssertionError(name + " did not compile:\n" + r.stderr[-1500:])
    return exe


def run(exe, args, env):
    e = {k: v for k, v in os.environ.items() if not k.startswith(("A2X", "SLOT_", "ARM2X86_", "H_"))}
    e.update(env)
    return subprocess.run([exe, *args], capture_output=True, text=True, env=e)


GUARD_MAIN = r"""
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static int f_argc; static char **f_argv;
static int *f_NSGetArgc(void) { return &f_argc; }
static char ***f_NSGetArgv(void) { return &f_argv; }
#define _NSGetArgc f_NSGetArgc
#define _NSGetArgv f_NSGetArgv
#include "a2x_setid.h"
GUARD
int main(int argc, char **argv) {
    char *hv[16]; int hc = 0;                      /* the kernel's [interpreter, program, args...] */
    hv[hc++] = "/usr/libexec/a2x/a2xhost";
    for (int i = 1; i < argc && hc < 15; i++) hv[hc++] = argv[i];
    hv[hc] = 0;
    umask(0);
    a2x_setid_guard(hc, hv);
    /* what host.c's main does next: A2X_GUEST, when set, names the guest; otherwise argv[1] does */
    const char *g = getenv("A2X_GUEST");
    printf("RUNS %s\n", g && *g ? g : (hc >= 2 ? hv[1] : "(none)"));
    mode_t m = umask(0); printf("UMASK %03o\n", (unsigned)m);
    static const char *n[] = { "SLOT_MAPFILE", "SLOT_DUMP_SKILL", "ARM2X86_SLOTS", "A2X_RBFB", "NVMTL_PLUGIN",
                               "MallocStackLogging", "KEEP_ME", 0 };
    for (int i = 0; n[i]; i++) printf("ENV %s %s\n", n[i], getenv(n[i]) ? "set" : "unset");
    return 0;
}
"""


@unittest.skipUnless(shutil.which("cc"), "no C compiler here")
class SetidLaunchRunsOnlyTheProgram(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.mkdtemp()
        host = read("host.c")
        cls.guard = build(cls.tmp, "guard", FAKE_IDS + GUARD_MAIN.replace("GUARD", cut(host, "static void a2x_setid_guard(")))

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def guard_run(self, program, env):
        r = run(self.guard, [program, "-p"], {**CALLER, **env})
        return r.returncode, dict(l.split(" ", 1) for l in r.stdout.splitlines() if l.startswith(("RUNS", "UMASK"))), r.stdout

    def test_a_setid_launch_with_A2X_GUEST_and_A2X_ARGV_SHIFT_set_runs_the_setid_program_itself_never_bin_bash(self):
        rc, out, raw = self.guard_run("/usr/bin/sudo", SETID)
        self.assertTrue(rc == 126 or out.get("RUNS") == "/usr/bin/sudo", raw)
        self.assertNotEqual(out.get("RUNS"), "/bin/bash", raw)

    def test_a_setid_launch_of_a_root_owned_program_that_is_not_setid_is_refused(self):
        rc, out, raw = self.guard_run("/bin/bash", SETID)
        self.assertEqual(rc, 126, raw)

    def test_a_setid_launch_drops_every_knob_the_caller_set_and_keeps_other_variables(self):
        rc, out, raw = self.guard_run("/usr/bin/sudo", SETID)
        for n in ("SLOT_MAPFILE", "SLOT_DUMP_SKILL", "ARM2X86_SLOTS", "A2X_RBFB", "NVMTL_PLUGIN", "MallocStackLogging"):
            self.assertIn(f"ENV {n} unset", raw)
        self.assertIn("ENV KEEP_ME set", raw)

    def test_a_setid_launch_creates_files_with_umask_022(self):
        rc, out, raw = self.guard_run("/usr/bin/sudo", SETID)
        self.assertEqual(out.get("UMASK"), "022", raw)

    # measured on macOS 27 (12-07, ps -o flags,uid,ruid): processes launchd starts as root with other effective IDs,
    # and one with P_SUGID from its exec label change; none of their files is setuid. Each must run as an ordinary launch.
    def test_windowserver_root_caller_with_effective_uid_88_is_not_setid(self):
        rc, out, raw = self.guard_run("/usr/bin/sudo", {"H_RUID": "0", "H_EUID": "88", "H_RGID": "0", "H_EGID": "88", "H_SUGID": "1"})
        self.assertEqual((rc, out.get("RUNS")), (0, "/bin/bash"), raw)

    def test_loginwindow_root_caller_with_effective_uid_501_is_not_setid(self):
        rc, out, raw = self.guard_run("/usr/bin/sudo", {"H_RUID": "0", "H_EUID": "501", "H_RGID": "20", "H_EGID": "20", "H_SUGID": "1"})
        self.assertEqual((rc, out.get("RUNS")), (0, "/bin/bash"), raw)

    def test_a_label_change_alone_p_sugid_with_equal_ids_is_not_setid(self):
        rc, out, raw = self.guard_run("/usr/bin/sudo", {"H_RUID": "235", "H_EUID": "235", "H_RGID": "235", "H_EGID": "235", "H_SUGID": "1"})
        self.assertEqual((rc, out.get("RUNS")), (0, "/bin/bash"), raw)

    def test_an_ordinary_user_running_a_setgid_program_is_setid(self):
        rc, out, raw = self.guard_run("/bin/bash", {"H_RUID": "501", "H_EUID": "501", "H_RGID": "20", "H_EGID": "0", "H_SUGID": "1"})
        self.assertEqual(rc, 126, raw)

    def test_control_a_launch_that_is_not_setid_is_left_alone(self):
        rc, out, raw = self.guard_run("/usr/bin/sudo", NOT_SETID)
        self.assertEqual((rc, out.get("RUNS")), (0, "/bin/bash"), raw)

    def test_the_early_start_library_takes_no_guest_from_a_setid_caller(self):
        # a2xpre.c whole, as an executable named a2xhost (its constructor acts only under that name)
        d = os.path.join(self.tmp, "pre"); os.makedirs(d, exist_ok=True)
        with open(os.path.join(INTERP, "a2xpre.c")) as fh:
            pre = fh.read()
        exe = build(d, "a2xhost", pre + FAKE_IDS + r"""
#include <stdio.h>
int main(void) { const char *g = getenv("A2X_GUEST"); printf("GUEST %s\n", g ? g : "(unset)"); return 0; }
""")
        # su, not sudo: the constructor reads the program to see that it is arm64, and sudo is not readable by others
        r = run(exe, ["/usr/bin/su", "-l"], {**CALLER, **SETID})
        self.assertIn("GUEST /usr/bin/su", r.stdout)
        r = run(exe, ["/bin/bash"], {**CALLER, **SETID})
        self.assertIn("GUEST (unset)", r.stdout, "a root-owned program that is not set-id must leave no guest")
        r = run(exe, ["/usr/bin/su", "-l"], {**CALLER, **NOT_SETID})
        self.assertIn("GUEST /bin/bash", r.stdout, "control: an ordinary launch keeps the launcher's A2X_GUEST")

    def test_SLOT_MAPFILE_in_a_setid_process_writes_nothing(self):
        slot = read("a64slot.c")
        body = ("#include <stdio.h>\n#include <stdlib.h>\n#include <unistd.h>\n#include \"a2x_setid.h\"\n" + FAKE_IDS
                + cut(slot, "static FILE *mapf(void) {")
                + "int main(void) { FILE *f = mapf(); if (f) { fputs(\"I 1 2 3\\n\", f); fclose(f); } return 0; }\n")
        exe = build(self.tmp, "mapf", body)
        made = os.path.join(self.tmp, "made-by-root")
        run(exe, [], {"SLOT_MAPFILE": made, **SETID})
        self.assertFalse(os.path.exists(made), "a set-id process created the file the caller named")
        run(exe, [], {"SLOT_MAPFILE": made, **NOT_SETID})
        self.assertTrue(os.path.exists(made), "control: an ordinary process still writes its map file")

    def test_SLOT_DUMP_SKILL_is_opened_only_outside_a_setid_process(self):
        slot = read("a64slot.c")
        self.assertIn('if (getenv("SLOT_DUMP_SKILL") && !a2x_setid_process()) df = fopen(getenv("SLOT_DUMP_SKILL"), "w");', slot)
        self.assertEqual(slot.count('fopen(getenv('), 1)


class SetidEnvironmentIsAnAllowList(unittest.TestCase):
    """Every name any part of the interpreter reads from the environment is dropped for a set-id launch, except the few
    reviewed here, which name nothing on disk. A new knob that is not covered fails this until it is."""
    KEPT = {"XPC_SERVICE_NAME", "XPC_FLAGS", "RB_DISABLE_GPU", "HOME"}   # RB_DISABLE_GPU: guest-only; HOME: a lab-only trace line

    def test_every_name_the_interpreter_reads_is_dropped_or_reviewed(self):
        h = read("a2x_setid.h")
        block = h[h.index("static const char *const prefix[]"):]
        prefixes = re.findall(r'"([^"]+)"', block[:block.index("};")])
        names = set()
        for f in sorted(os.listdir(INTERP)):
            if f.endswith((".c", ".h", ".cpp")):
                with open(os.path.join(INTERP, f), errors="replace") as fh:
                    names |= set(re.findall(r'(?:getenv|A2X_DBGENV|secure_getenv)\(\s*"([A-Za-z0-9_]+)"', fh.read()))
        self.assertIn("SLOT_MAPFILE", names)                         # the scan sees the reads (positive control)
        loose = sorted(n for n in names if not n.startswith(tuple(prefixes)) and n not in self.KEPT)
        self.assertEqual(loose, [], "names a set-id caller could still set for the host")
        for need in ("A2X", "ARM2X86_", "SLOT_", "DYLD_", "NVMTL_", "Malloc"):
            self.assertIn(need, prefixes)

    def test_the_per_program_settings_file_cannot_put_a_dropped_name_back_for_a_setid_program(self):
        host = read("host.c")
        fn = host[host.index("static void a2x_guest_env(const char *guest) {"):]
        fn = fn[:fn.index("\n}\n")]
        self.assertLess(fn.index("if (a2x_setid_process() && a2x_setid_dropped(kv)) continue;"), fn.index("setenv(kv, eq + 1, 1);"))


if __name__ == "__main__":
    unittest.main()
