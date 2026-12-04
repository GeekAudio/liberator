"""Compat patch -10: the ABI 3 handshake gate (Tests/bridge_abi3_selftest.c, `make test-abi3`). Static checks here; the gate itself
builds and runs on the mini."""
import os
import pathlib
import re
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
PATCH = ROOT / "docs/rtw89-compat-ath-wifi-10.patch"


class Patch10(unittest.TestCase):
    text = PATCH.read_text()

    def test_it_adds_one_test_file_and_a_makefile_target_and_changes_no_production_code(self):
        files = re.findall(r"^diff --git a/(\S+) b/\S+$", self.text, re.M)
        self.assertEqual(sorted(files), ["Makefile", "Tests/bridge_abi3_selftest.c"])
        self.assertIn("test-abi3", self.text)
        self.assertIn(".PHONY: all kexts wifi27 daemon tools package clean test-abi3", self.text)

    def test_it_links_the_real_host_layer_and_host_library_against_a_fake_iokit(self):
        for real in ("Daemon/rt/host_pci.c", "Daemon/rt/host_sync.c", "Kexts/RTW89Bridge/rtwb.c"):
            self.assertIn(real, self.text)
        for fake in ("IOConnectCallScalarMethod(", "IOConnectMapMemory64(", "IOServiceOpen(", "kIOMainPortDefault"):
            self.assertIn(fake, self.text)
        added = "\n".join(l for l in self.text.splitlines() if l.startswith("+") and not l.startswith("+++"))
        self.assertNotIn("-framework IOKit", added)   # nothing real is loaded

    def test_the_arms_cover_the_four_kinds_of_kext_and_the_two_style_caller(self):
        for arm in ("ABI 3 kext, no BAR 0: the bridge opens", "ABI 2 kext: the host layer still opens",
                    "abi3() is 0, so the probe refuses with 'bridge kext speaks ABI 2'",
                    "BAR 2 optional, BAR 0 exposed: the bridge opens without BAR 2",
                    "BAR 2 missing and not optional: open fails", "BAR 0 announced but unmappable: open fails",
                    "2-style INFO call: ten outputs, ABI word 2"):
            self.assertIn(arm, self.text, arm)

    def test_the_refusal_the_gate_stands_for_is_in_patch_9(self):
        p9 = (ROOT / "docs/rtw89-compat-ath-wifi-9.patch").read_text()
        self.assertIn("if (!lkpi_host_bridge_abi3(&abi3_flags))", p9)
        self.assertIn("bridge kext speaks ABI 2 (no BAR 0 support)", p9)

    def test_it_applies_to_the_tree_with_patch_9(self):
        tree = os.environ.get("NULLMOTH_RTW89") or str(pathlib.Path.home() / "Work/nullmoth/rtw89-macos")
        if not (pathlib.Path(tree) / ".git").exists():
            self.skipTest("no rtw89 checkout")
        with tempfile.TemporaryDirectory() as d:
            r = subprocess.run(["git", "clone", "-q", "--local", "-b", "b8/compat-ath-wifi", tree, d], capture_output=True)
            if r.returncode or subprocess.run(["git", "-C", d, "checkout", "-q", "7cc5ede"], capture_output=True).returncode:
                self.skipTest("commit 7cc5ede (patch -9 applied) not in the checkout")
            r = subprocess.run(["git", "-C", d, "apply", "--check", str(PATCH)], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)


if __name__ == "__main__":
    unittest.main()
