#!/usr/bin/env python3
"""Pins for the engine and sandbox source fixes that open Beta 8 rows rely on (BRD-S1, B7B-5 and CAR-B7-5, CAR-MP-CAT).
The behaviour itself can only be shown on a Mac Pro running 27 (runs R1, R4 and R8 in docs/lib-runs-needed-1202.md); these
arms keep the repo source from losing the fix again, and each is checked in both directions: the anchor is found in the
shipped source, and a copy with the anchor removed is refused."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


def source(name):
    return (ROOT / "source" / name).read_text(encoding="utf-8")


def missing(text, anchors):
    return [a for a in anchors if a not in text]


class SourceFixes(unittest.TestCase):
    def test_spotlight_bulk_permission_check_is_dispatched(self):  # BRD-S1
        s = source("sandbox/sandbox.c")
        anchors = ["static __attribute__((noinline)) int sb_check_bulk(user_addr_t arg)",
                   "if (call == SB_CHECK_BULK) return sb_check_bulk(arg);"]
        self.assertEqual(missing(s, anchors), [])
        self.assertEqual(missing(s.replace(anchors[1], ""), anchors), [anchors[1]])

    def test_a_hosted_guest_gets_its_own_process_path_and_its_children_do_not(self):  # B7B-5, CAR-B7-5
        pre, disp, host = source("interp/a2xpre.c"), source("interp/a2xdispatch.c"), source("interp/host.c")
        self.assertIn('setenv("CFProcessPath", guest, 1);', pre)       # guest = argv[1], or its checked path when set-id
        self.assertIn('setenv("CFProcessPath", guest, 1)', disp)
        self.assertIn('setenv("CFProcessPath", guest, 1) != 0 || setenv("A2X_GUEST", guest, 1) != 0', host)
        self.assertIn("CFProcessPath names THIS guest and must not reach a program it starts", host)
        self.assertEqual(missing(host.replace("must not reach a program it starts", ""), ["must not reach a program it starts"]),
                         ["must not reach a program it starts"])

    def test_a_catalyst_app_starts_in_the_cat_host_with_its_argv_shifted(self):  # CAR-MP-CAT
        pre, disp, host = source("interp/a2xpre.c"), source("interp/a2xdispatch.c"), source("interp/host.c")
        self.assertIn('strcmp(b, "a2xhost") != 0 && strcmp(b, "a2xhost-cat") != 0', pre)
        self.assertIn('setenv("A2X_ARGV_SHIFT", "1", 1);', pre)
        self.assertIn('#define HOST_CAT  HOST_DIR "/a2xhost-cat"', disp)
        self.assertIn('"/usr/libexec/a2x/a2xhost-cat"', host)
        self.assertIn('if (getenv("A2X_ARGV_SHIFT")) {', host)
        self.assertEqual(missing(pre.replace('"a2xhost-cat"', '""'), ['strcmp(b, "a2xhost-cat") != 0']), ['strcmp(b, "a2xhost-cat") != 0'])


if __name__ == "__main__":
    unittest.main()
