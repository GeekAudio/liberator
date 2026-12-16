"""Every placed file loses com.apple.quarantine, because nothing else drops it.

launchd refuses a job file carrying com.apple.quarantine with error 155. A downloaded .tar.gz carries that attribute
on every file it unpacks: a Broadwell laptop reported com.apple.kernelmanagement.auxkcload and every com.nullmoth.*
job refused that way, the collection loader never ran, and macOS 27 started with no driver at all.

MEASURED on macOS 27.2, and it is the whole reason this is written the way it is: `cp`, `cp -X` and
`ditto --noextattr --norsrc` all leave the attribute on the destination. Removing it is the only thing that works, so
all four packages remove it from each file they place. The control below is the measurement itself.
"""
import os
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PACKAGES = ("system/install-system.sh", "driver/install-driver.sh",
            "driver_test/install-igpu.sh", "driver_apple/install-apple.sh")
QUARANTINE = "com.apple.quarantine"


def text(name):
    with open(os.path.join(ROOT, "kit", name), encoding="utf-8") as fh:
        return fh.read()


def xattrs(path):
    return subprocess.run(["/usr/bin/xattr", path], capture_output=True, text=True).stdout.split()


def quarantined(d, name="src.plist"):
    """A file carrying the attribute, or a skip when the filesystem cannot keep it."""
    p = os.path.join(d, name)
    with open(p, "w") as fh:
        fh.write("<plist/>")
    ok = subprocess.run(["/usr/bin/xattr", "-w", QUARANTINE, "0081;0;Safari;", p], capture_output=True)
    return p if ok.returncode == 0 and QUARANTINE in xattrs(p) else None


class EveryPackage(unittest.TestCase):
    def test_all_four_remove_it_from_what_they_place(self):
        for name in PACKAGES:
            s = text(name)
            self.assertIn("unquarantine() {", s, name)
            self.assertIn('xattr -d', s, name)
            self.assertIn("unquarantine ", s.split("unquarantine() {", 1)[1], f"{name}: defined but never called")

    def test_the_measurement_is_written_beside_the_code(self):
        # so the next reader does not replace it with cp -X, which does not work
        for name in PACKAGES:
            self.assertIn("MEASURED on macOS 27.2", text(name), name)
            self.assertIn("error 155", text(name), name)

    def test_removing_it_never_fails_the_install(self):
        for name in PACKAGES:
            line = next(l for l in text(name).splitlines() if l.startswith("unquarantine() {"))
            self.assertIn("2>/dev/null", line, name)
            self.assertIn("return 0", line, name)

    def test_the_two_folder_copies_remove_it_through_the_tree(self):
        # put() in these two takes folders as well as files
        for name in ("driver_test/install-igpu.sh", "driver_apple/install-apple.sh"):
            self.assertIn("xattr -dr", text(name), name)


class Measured(unittest.TestCase):
    """What actually drops the attribute on this macOS."""

    def test_a_plain_copy_keeps_it(self):
        with tempfile.TemporaryDirectory() as d:
            src = quarantined(d)
            if not src:
                self.skipTest("this filesystem does not keep extended attributes")
            dst = os.path.join(d, "plain.plist")
            subprocess.run(["/bin/cp", src, dst], capture_output=True, check=True)
            self.assertIn(QUARANTINE, xattrs(dst))

    def test_cp_without_extended_attributes_keeps_it_too(self):
        # THE CONTROL FOR THE WHOLE FIX: -X is not enough, which is why the attribute is removed explicitly
        with tempfile.TemporaryDirectory() as d:
            src = quarantined(d)
            if not src:
                self.skipTest("this filesystem does not keep extended attributes")
            dst = os.path.join(d, "x.plist")
            subprocess.run(["/bin/cp", "-X", src, dst], capture_output=True, check=True)
            self.assertIn(QUARANTINE, xattrs(dst))

    def test_ditto_without_extended_attributes_keeps_it_on_macos_27_and_drops_it_on_26(self):
        """Measured on four machines: macOS 27.0 and 27.2 keep the flag through ditto --noextattr, macOS 26.5.1 and
        26.7.1 drop it. The packages run on both, so they never rely on a copy to drop it (cp -X keeps it on all four)."""
        with tempfile.TemporaryDirectory() as d:
            src = quarantined(d)
            if not src:
                self.skipTest("this filesystem does not keep extended attributes")
            dst = os.path.join(d, "dt.plist")
            subprocess.run(["/usr/bin/ditto", "--noextattr", "--norsrc", src, dst], capture_output=True)
            major = int(subprocess.run(["/usr/bin/sw_vers", "-productVersion"], capture_output=True, text=True).stdout.split(".")[0])
            if major >= 27:
                self.assertIn(QUARANTINE, xattrs(dst))
            else:
                self.assertNotIn(QUARANTINE, xattrs(dst))

    def test_the_helper_the_packages_use_removes_it_and_keeps_the_content(self):
        with tempfile.TemporaryDirectory() as d:
            src = quarantined(d)
            if not src:
                self.skipTest("this filesystem does not keep extended attributes")
            line = next(l for l in text("system/install-system.sh").splitlines() if l.startswith("unquarantine() {"))
            r = subprocess.run(["/bin/bash", "-c", f"set -u\n{line}\nunquarantine {src!r}"],
                               capture_output=True, text=True, timeout=30)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertNotIn(QUARANTINE, xattrs(src))
            with open(src) as fh:
                self.assertEqual(fh.read(), "<plist/>")

    def test_the_helper_succeeds_on_a_file_that_never_had_it(self):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "clean.plist")
            with open(p, "w") as fh:
                fh.write("<plist/>")
            line = next(l for l in text("system/install-system.sh").splitlines() if l.startswith("unquarantine() {"))
            r = subprocess.run(["/bin/bash", "-c", f"set -u\n{line}\nunquarantine {p!r}"],
                               capture_output=True, text=True, timeout=30)
            self.assertEqual((r.returncode, r.stderr), (0, ""))


if __name__ == "__main__":
    unittest.main()
