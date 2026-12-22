"""The 1401 command line hands --apple-fetched and --apple-work to the build policy (macOS 27 Apple fetch)."""
import contextlib
import io
import os
import sys
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from p1401 import __main__ as cli  # noqa: E402
from p1401 import engine  # noqa: E402


class Flags(unittest.TestCase):
    def run_cli(self, *extra):
        seen = {}

        def fake_build(report, acpi, out, pol, echo=False, download=True):
            seen["pol"] = pol
            return mock.Mock(ok=True, macos_version="27", smbios="x", needs_oclp=False, error="", decisions=[])
        with mock.patch.object(engine, "build", fake_build), contextlib.redirect_stdout(io.StringIO()):
            rc = cli.main(["build", "report.json", "acpi", "/tmp/out-unused", *extra])
        return rc, seen["pol"]

    def test_both_flags_reach_the_policy(self):
        rc, pol = self.run_cli("--apple-fetched", "/Volumes/Scratch/apple", "--apple-work", "/Volumes/Scratch/work")
        self.assertEqual(rc, 0)
        self.assertEqual((pol.apple_fetched, pol.apple_work), ("/Volumes/Scratch/apple", "/Volumes/Scratch/work"))

    def test_without_the_flags_the_policy_fields_are_empty_so_the_environment_decides(self):
        _rc, pol = self.run_cli()
        self.assertEqual((pol.apple_fetched, pol.apple_work), ("", ""))


if __name__ == "__main__":
    unittest.main()
