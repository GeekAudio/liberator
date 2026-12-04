"""The report's PHYSMAP counts line (nullmoth-setup.sh physmap_summary): counts per guard, the largest size, and the
name of the process behind it, from a fake kernel log. Negative arms: no events, unrelated lines, a pid that is gone."""
import os, subprocess, sys, tempfile, unittest

SETUP = os.path.join(os.path.dirname(__file__), "..", "Resources", "nullmoth-setup.sh")


def function_text():
    lines = open(SETUP).read().split("\n")
    a = next(i for i, l in enumerate(lines) if l.startswith("  physmap_summary() {"))
    b = next(i for i in range(a, len(lines)) if lines[i] == "  }")
    return "\n".join(lines[a:b + 1])


def run(log, ps_names, instrumented=True):
    with tempfile.TemporaryDirectory() as t:
        stub = os.path.join(t, "ps")
        with open(stub, "w") as f:   # ps -p <pid> -o comm=
            f.write('#!/bin/bash\ncase "$2" in\n' + "".join(f'  {p}) echo "{n}";;\n' for p, n in ps_names.items()) + "esac\n")
        os.chmod(stub, 0o755)
        sc = os.path.join(t, "sysctl")   # sysctl -N debug.nvrm_physmap: succeeds only on an instrumented driver
        with open(sc, "w") as f:
            f.write("#!/bin/bash\n" + ("exit 0\n" if instrumented else "exit 1\n"))
        os.chmod(sc, 0o755)
        km = os.path.join(t, "kmutil")
        with open(km, "w") as f:
            f.write("#!/bin/bash\necho '  1 0 0x0 0x0 0x0 com.nullmoth.NVRM (1.9.3) <1>'\n")
        os.chmod(km, 0o755)
        script = function_text() + "\nPATH=" + t + ":$PATH\nphysmap_summary\n"
        r = subprocess.run(["/bin/bash", "-c", script], input=log, capture_output=True, text=True)
        return r.stdout.strip()


def line(kind, size, uid, pid):
    return f"2026-12-02 03:00:00.1 Df kernel[0:1] (NVRM) NVRM-xnu: PHYSMAP {kind} phys 0x0 +0x{size:x} extra 0x{(uid << 32) | pid:x}\n"


class Physmap(unittest.TestCase):
    def test_counts_max_and_process_name_without_the_uid(self):
        log = (line("BAR-MAP-UNPRIV", 0x4000, 501, 4242) + line("PIN-CAP-REFUSED", 1 << 20, 501, 777)
               + line("PIN-CAP-REFUSED", 1 << 30, 501, 778) + line("PIN-HALF-CAP", 1 << 29, 0, 0))
        out = run(log, {4242: "/Applications/Evil.app/Contents/MacOS/evil", 778: "bigpin"})
        self.assertIn("BAR-MAP-UNPRIV 1 (max 16384 bytes, by evil)", out)
        self.assertIn("PIN-CAP-REFUSED 2 (max 1073741824 bytes, by bigpin)", out)
        self.assertIn("PIN-HALF-CAP 1 (max 536870912 bytes)", out)
        self.assertNotIn("501", out, out)

    def test_a_process_that_exited_is_gone(self):
        self.assertIn("by gone", run(line("PIN-CAP-REFUSED", 4096, 501, 999), {}))

    def test_no_events_and_unrelated_lines_say_none(self):
        self.assertEqual(run("", {}), "PHYSMAP counts: none in this boot's log")
        other = "kernel: NVRM-xnu: PHYSMAP FOREIGN-KMAP phys 0x0 +0x1000 extra 0x0\nkernel: unrelated\n"
        self.assertEqual(run(other, {}), "PHYSMAP counts: none in this boot's log")

    def test_not_instrumented_is_never_reported_as_none(self):
        out = run("", {}, instrumented=False)
        self.assertEqual(out, "PHYSMAP counts: not instrumented (driver 1.9.3)")
        self.assertNotIn("none", out)
        # even a log with events is not read as counts when the driver does not count them
        self.assertIn("not instrumented", run(line("PIN-CAP-REFUSED", 4096, 501, 9), {}, instrumented=False))


class Mc3Count(unittest.TestCase):
    """The Machine Check census count reads the line the way real uploaded panics carry it (JSON, lowercase hex)."""
    def count(self, files):
        lines = open(SETUP).read().split("\n")
        a = next(i for i, l in enumerate(lines) if l.startswith("  mc3_panic_count() {"))
        with tempfile.TemporaryDirectory() as t:
            for n, body in files.items():
                open(os.path.join(t, n), "w").write(body)
            r = subprocess.run(["/bin/bash", "-c", lines[a] + f"\nmc3_panic_count {t}\n"], capture_output=True, text=True)
            return r.stdout.strip()

    def test_counts_only_panics_with_the_signature(self):
        real = '{"macOSPanicString":"Processor 1: IA32_MCG_STATUS: 0x0000000000000005\\n IA32_MC3_STATUS(0x40d): 0xb20000000000040e\\nmp_kdp_enter()"}'
        self.assertEqual(self.count({"a.panic": real, "b.panic": real, "c.panic": '{"macOSPanicString":"other panic"}', "d.txt": real}), "2")

    def test_no_panic_files_reads_zero_not_an_error(self):
        self.assertEqual(self.count({}), "0")


if __name__ == "__main__":
    unittest.main()
