"""The log collector records the power log: sleeps, wakes, failure codes and what holds the Mac awake."""
import os
import pathlib
import subprocess
import tempfile
import unittest

SCRIPT = pathlib.Path(__file__).resolve().parents[1] / "Resources/nullmoth-setup.sh"
# real shapes: "PMRD: Sleep failure code" is a kernel line; pmset -g log prints these row styles
PMLOG = """2026-10-23 05:40:01 +0000 Sleep                  Entering Sleep state due to 'Clamshell Sleep':TCPKeepAlive=active Using Batt (Charge:81%) 3 secs
2026-10-23 05:45:15 +0000 Wake                   Wake [CDNVA] due to NUB3/HID Activity: Using AC (Charge:81%) 7 secs
2026-10-23 05:45:20 +0000 Failure                Sleep failure code 0x00000000 0x0000001f
2026-10-23 05:46:00 +0000 Assertions             PID 123(powerd) Created InternalPreventSleep "x" 00:00:10 id:0x1 [System: PrevIdle]
"""


def function():
    t = SCRIPT.read_text()
    a = t.index("sleep_wake_record() {")
    return t[a:t.index("\n}\n", a) + 3]


class SleepWake(unittest.TestCase):
    def run_it(self, pm_ok=True):
        with tempfile.TemporaryDirectory() as d:
            d = pathlib.Path(d)
            (d / "bin").mkdir()
            (d / "log").write_text(PMLOG)
            (d / "bin/pmset").write_text('#!/bin/bash\n[ -f "$PMDIR/missing" ] && exit 3\n'
                                         'case "$*" in "-g log") cat "$PMDIR/log";; "-g assertions") echo "Assertion status system-wide: PreventUserIdleSystemSleep 1";; *) echo " sleep 1";; esac\n')
            (d / "bin/pmset").chmod(0o755)
            if not pm_ok:
                (d / "missing").write_text("")
            prog = 'bounded() { shift; "$@"; }\n' + function() + "sleep_wake_record\n"
            env = dict(os.environ, PATH=f"{d}/bin:/usr/bin:/bin", PMDIR=str(d))
            return subprocess.run(["/bin/bash", "-c", prog], capture_output=True, text=True, env=env, timeout=30)

    def test_failure_code_reason_and_assertions_are_recorded(self):
        r = self.run_it()
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("Sleep failure code 0x00000000 0x0000001f", r.stdout)
        self.assertIn("Entering Sleep state due to 'Clamshell Sleep'", r.stdout)
        self.assertIn("Wake [CDNVA] due to NUB3/HID Activity", r.stdout)
        self.assertIn("PreventUserIdleSystemSleep", r.stdout)
        self.assertNotIn("Created InternalPreventSleep", r.stdout, "assertion rows of the log are not kept, only the summary")

    def test_a_failing_pmset_does_not_stop_the_collection(self):
        r = self.run_it(pm_ok=False)
        self.assertEqual(r.returncode, 0)
        self.assertIn("== power log", r.stdout)

    def test_the_collector_writes_it_into_its_own_file(self):
        self.assertIn('sleep_wake_record > "$COLLECT/sleep-wake.txt"', SCRIPT.read_text())


if __name__ == "__main__":
    unittest.main()
