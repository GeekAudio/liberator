"""The log collector names the files behind 'error 94' page-in failures. The lines below are real shapes from field uploads."""
import os
import pathlib
import subprocess
import tempfile
import unittest

SCRIPT = pathlib.Path(__file__).resolve().parents[1] / "Resources/nullmoth-setup.sh"
LINES = """2026-10-28 13:03:42.330 Df kernel[0:671d] (apfs) apfs_pagein:15328: os.dmgs1 ino 10723/10723 pl_offset 0 f_offset 240898048 size 4096 file size 0 error 94 (system_profiler)
2026-11-10 18:03:09.924 Df kernel[0:5dd9] decmpfs.c:1624:decmpfs_pagein_compressed: <private>: Verification failed with error 94, uplPos = 3653632, uplSize = 16384, did_read = 16384, valid_pages = 1, invalid_pages = 3, tail_page_valid = 1
2026-11-10 18:03:09.925 Df kernel[0:5dd9] (apfs) apfs_pagein:15350: disk1s4 ino 1152921500312575936/1152921500312575936 pl_offset 0 f_offset 3661824 size 4096 file size 0 error 94 (bluetoothd)
2026-11-20 12:01:40.083 Df kernel[0:33a3] (apfs) apfs_pagein:15350: os.dmgs1 ino 10723/10723 pl_offset 0 f_offset 277454848 size 4096 file size 0 error 94 (AboutExtension)
"""


def function():
    t = SCRIPT.read_text()
    a = t.index("err94_files() {")
    return t[a:t.index("\n}\n", a) + 3]


class Err94(unittest.TestCase):
    def run_it(self, lines):
        with tempfile.TemporaryDirectory() as d:
            d = pathlib.Path(d)
            (d / "bin").mkdir()
            # stand-ins: find answers per inode and records its arguments; bounded just runs the command
            (d / "bin/find").write_text('#!/bin/bash\\necho "find $*" >> "$LOG"\\nfor a; do last=$a; done\\n'
                                        '[ "$last" = "-print" ] || exit 0\\nshift 3; echo "/System/found-$1"\\n'.replace("\\n", "\n"))
            (d / "bin/find").chmod(0o755)
            (d / "lines").write_text(lines)
            prog = 'bounded() { shift; "$@"; }\n' + function() + f'err94_files {d}/lines\n'
            env = dict(os.environ, PATH=f"{d}/bin:/usr/bin:/bin", LOG=str(d / "log"))
            r = subprocess.run(["/bin/bash", "-c", prog], capture_output=True, text=True, env=env, timeout=30)
            log = (d / "log").read_text() if (d / "log").exists() else ""
            return r, log

    def test_real_shapes_name_the_inodes_and_processes(self):
        r, log = self.run_it(LINES)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("error 94 lines: 4", r.stdout)
        self.assertIn("compressed-file verification failures: 1", r.stdout)
        self.assertIn("ino 10723 (read by system_profiler):", r.stdout)
        self.assertEqual(log.count("-inum 10723"), 1, "an inode seen twice is searched once")
        self.assertIn("-inum 1152921500312575936", log)

    def test_the_search_stays_on_the_system_volume_and_is_capped(self):
        many = "".join(f"x (apfs) apfs_pagein:1: v ino {i}/{i} pl_offset 0 error 94 (p{i})\n" for i in range(1, 9))
        _, log = self.run_it(many)
        self.assertEqual(len(log.splitlines()), 3)
        self.assertTrue(all(l.startswith("find -x / -inum") for l in log.splitlines()))

    def test_no_error_94_lines_searches_nothing(self):
        r, log = self.run_it("nothing here\n")
        self.assertIn("error 94 lines: 0", r.stdout)
        self.assertEqual(log, "")

    def test_the_collector_calls_it_with_a_bounded_query(self):
        t = SCRIPT.read_text()
        self.assertIn('err94_files "$COLLECT/.err94-lines"', t)
        self.assertIn('eventMessage CONTAINS "error 94"', t)
        self.assertIn('page-in-errors.txt', t)


if __name__ == "__main__":
    unittest.main()
