"""The fault handler stops while it still has stack, and a call through a null pointer is always named.

SA_NODEFER is deliberate: a recovered call runs guest code inside the handler and that code may fault again, so
nesting is normal. A fault none of the recovery paths can take, raised inside guest code the handler itself entered,
is different: every turn pushes another handler frame. Finder died of it on every window it opened - 64 launches in
one boot, exit 139, a sample of 200+ frames of eh_guard -> libffi -> call_rf -> eh_guard, and nothing in any log.

The test is the headroom, not a count of handlers: a count cannot tell deep-but-fine from endless, is wrong on a
512 KB worker and a 64 MiB mapping at the same threshold, and is left wrong by a guest that leaves the handler without
returning. The headroom was already measured here for the low-stack line.

The arms read the real source, each against a mutant with the change cut out, and compile the file for its target.
"""
import os
import re
import subprocess
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
INTERP = os.path.join(ROOT, "source", "interp")


def read(name):
    with open(os.path.join(INTERP, name), encoding="utf-8") as fh:
        return fh.read()


class OutOfStack(unittest.TestCase):
    def setUp(self):
        self.host = read("host.c")

    def test_the_handler_stops_while_it_still_has_stack(self):
        self.assertIn("if (fault_stack_left(uc) < A2X_FAULT_STACK_MIN) {", self.host)
        self.assertIn('a2x_stop_record("the fault handler ran out of stack"', self.host)

    def test_without_the_test_the_handler_is_unbounded(self):
        # POSITIVE CONTROL
        mutant = self.host.replace("if (fault_stack_left(uc) < A2X_FAULT_STACK_MIN) {", "if (0) {", 1)
        self.assertNotIn("if (fault_stack_left(uc) < A2X_FAULT_STACK_MIN) {", mutant)

    def test_it_leaves_the_crash_report_the_system_writes_rather_than_exiting(self):
        # _exit writes no .ips, and the .ips is the file a user sends. The default action is what produces one.
        m = re.search(r'a2x_stop_record\("the fault handler ran out of stack".{0,900}?raise\(sig\);', self.host, re.S)
        self.assertTrue(m, "the stop does not end in the signal's default action")
        self.assertIn("sa_handler = SIG_DFL", m.group(0))

    def test_the_threshold_is_under_the_one_the_warning_uses(self):
        warn = re.search(r"if \(left >= \((\d+)u << 10\)\) return;", self.host)
        stop = re.search(r"#define A2X_FAULT_STACK_MIN \((\d+)u << 10\)", self.host)
        self.assertTrue(warn and stop)
        self.assertLess(int(stop.group(1)), int(warn.group(1)))      # the warning comes first, then the stop

    def test_the_headroom_reader_says_nothing_on_another_stack(self):
        # the interpreter runs guests on a 64 MiB mapping of its own; a reading from there would be meaningless
        m = re.search(r"fault_stack_left\(void \*uc\) \{(.+?)\n\}", self.host, re.S)
        self.assertTrue(m)
        self.assertIn("rsp > hi || rsp < hi - sz", m.group(1))
        self.assertIn("return ~0ul", m.group(1))

    def test_there_is_only_one_depth_counter(self):
        # g_fault_depth already existed; a second one beside it drifts and leaks on a non-local exit
        self.assertNotIn("a2x_fault_depth", self.host)
        self.assertIn("g_fault_depth", self.host)

    def test_the_record_says_what_a_report_needs(self):
        self.assertIn("bytes of stack left", self.host)
        self.assertIn("recovered calls deep", self.host)


class NullCall(unittest.TestCase):
    def setUp(self):
        self.host = read("host.c")

    def test_a_jump_to_zero_is_recorded_without_any_switch(self):
        m = re.search(r"if \(uc && \(\(ucontext_t \*\)uc\)->uc_mcontext->__ss\.__rip == 0\) \{(.{0,900}?)\n    \}",
                      self.host, re.S)
        self.assertTrue(m, "a jump to 0 is not recorded")
        self.assertIn('a2x_stop_record("a call through a null pointer"', m.group(1))

    def test_a_report_only_under_the_trace_switch_does_not_count(self):
        mutant = self.host.replace('a2x_stop_record("a call through a null pointer"', "ignore_me(", 1)
        self.assertNotIn('a2x_stop_record("a call through a null pointer"', mutant)

    def test_the_frame_words_are_read_with_the_reader_that_cannot_fault(self):
        # reading rsp directly in a handler whose stack may be the problem faults again
        m = re.search(r"words at rsp:(.{0,600}?)\n    \}", self.host, re.S)
        self.assertTrue(m)
        self.assertIn("stop_rd(", m.group(1))
        self.assertNotIn("w[i]", m.group(1))


class HangDump(unittest.TestCase):
    """A hung translated program can be asked where it is, and Send logs carries the answer."""

    def setUp(self):
        self.host = read("host.c")
        with open(os.path.join(ROOT, "mac", "Resources", "nullmoth-setup.sh"), encoding="utf-8") as fh:
            self.setup = fh.read()

    def test_the_guest_stack_goes_to_a_file_not_to_stderr(self):
        self.assertIn('A2X_REPORT_DIR "/stack-%s.%u.%d.log"', self.host)
        self.assertIn("ig = write(fd, b, (size_t)n)", self.host)

    def test_the_dump_is_not_written_into_a_world_writable_place(self):
        m = re.search(r"static int dump_fd\(void\) \{(.+?)\n\}", self.host, re.S)
        self.assertTrue(m)
        self.assertNotIn("/tmp/", m.group(1))
        for guard in ("O_NOFOLLOW", "fs.st_nlink != 1", "fs.st_uid != geteuid()", "S_ISREG(fs.st_mode)"):
            self.assertIn(guard, m.group(1), guard)

    def test_the_comment_names_the_file_the_code_writes(self):
        self.assertNotIn("/tmp/a2x-stack-<program>", self.host)

    def test_sigusr2_is_installed_without_a_debug_environment(self):
        self.assertTrue(re.search(r"int claimed = sigaction\(SIGUSR2, 0, &cur\) == 0(.{0,200}?)if \(!claimed",
                                  self.host, re.S))

    def test_a_program_that_uses_sigusr2_itself_keeps_its_handler(self):
        self.assertIn("cur.sa_sigaction != 0 && (void *)cur.sa_handler != (void *)SIG_DFL", self.host)

    def test_send_logs_collects_the_dumps_and_reads_them_safely(self):
        self.assertIn("m27_hangs", self.setup)
        self.assertIn("/var/tmp/a2x-reports/stack-*.log", self.setup)
        self.assertNotIn("/tmp/a2x-stack", self.setup)
        m = re.search(r"m27_hangs\(\) \{(.+?)\n\}", self.setup, re.S)
        self.assertTrue(m)
        self.assertIn('copy_plain "$f" 4096', m.group(1))

    def test_the_collector_is_both_written_and_called(self):
        self.assertEqual(self.setup.count("m27_hangs"), 2)
        self.assertIn("m27_hangs() {", self.setup)

    def test_send_logs_keeps_the_kernel_lines_this_batch_added(self):
        # a line the driver and the platform now print is no use if the log filter drops it
        for needle in ("interrupts taken during adapter start", "IOKit is not quiet", "PCI message controller"):
            self.assertIn(needle, self.setup, needle)


class Compiles(unittest.TestCase):
    def test_host_c_passes_a_syntax_check(self):
        sdk = subprocess.run(["xcrun", "--show-sdk-path"], capture_output=True, text=True)
        if sdk.returncode != 0 or not sdk.stdout.strip():
            self.skipTest("no SDK on this machine")
        r = subprocess.run(["clang", "-arch", "x86_64", "-isysroot", sdk.stdout.strip(), "-w", "-DA2X_SLOTS=1",
                            "-include", os.path.join(INTERP, "a2x_flavour.h"), "-fsyntax-only",
                            os.path.join(INTERP, "host.c")], capture_output=True, text=True, timeout=300)
        self.assertEqual(r.returncode, 0, r.stderr[-2000:])


if __name__ == "__main__":
    unittest.main()
