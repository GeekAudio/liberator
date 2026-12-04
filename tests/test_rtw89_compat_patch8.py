"""Compat patch -8 (mt7921's five PCI functions): new code only, in a file of its own, so no existing daemon object changes."""
import os
import pathlib
import re
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
PATCH = ROOT / "docs/rtw89-compat-ath-wifi-8.patch"
FUNCS = ("pci_enable_device_mem", "pci_save_state", "pci_restore_state", "pcim_iomap_region", "device_init_wakeup")


class Patch8(unittest.TestCase):
    text = PATCH.read_text()

    def test_it_adds_exactly_one_new_file_and_edits_nothing_else(self):
        files = re.findall(r"^diff --git a/(\S+) b/\S+$", self.text, re.M)
        self.assertEqual(files, ["Daemon/rt/lkpi_pci_mt7921.c"])
        self.assertIn("new file mode", self.text)
        self.assertEqual([l for l in self.text.splitlines() if l.startswith("-") and not l.startswith("---")], [])

    def test_it_defines_each_of_the_five_functions_once(self):
        for f in FUNCS:
            self.assertEqual(len(re.findall(r"^\+[a-z_ ]*\*?\s*" + f + r"\(", self.text, re.M)), 1, f)

    def test_each_is_a_wrapper_over_the_calls_the_bridge_already_has(self):
        body = self.text
        for call in ("pci_enable_device(pdev)", "pci_read_config_dword", "pci_write_config_dword", "pci_request_regions",
                     "pci_iomap(pdev, bar, 0)", "device_set_wakeup_enable"):
            self.assertIn(call, body, call)
        for new in ("lkpi_host_", "IOConnect", "IOKit"):
            self.assertNotIn("+" + new, body.replace("\n+", "\n+ ").replace("+ ", "+"), new)

    def test_it_applies_to_the_daemon_tree_when_one_is_at_hand(self):
        tree = os.environ.get("NULLMOTH_RTW89") or str(pathlib.Path.home() / "Work/nullmoth/rtw89-macos")
        if not (pathlib.Path(tree) / ".git").exists():
            self.skipTest("no rtw89 checkout")
        with tempfile.TemporaryDirectory() as d:
            subprocess.run(["git", "clone", "-q", "--local", tree, d], check=True, capture_output=True)
            # the tree may already carry this patch (patch -8 is applied on rtw89 b8/compat-ath-wifi): check against the commit
            # just before it, 199c608 (patch -7 only)
            if subprocess.run(["git", "-C", d, "checkout", "-q", "199c608"], capture_output=True).returncode:
                self.skipTest("base commit 199c608 not in the checkout")
            r = subprocess.run(["git", "-C", d, "apply", "--check", str(PATCH)], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)


if __name__ == "__main__":
    unittest.main()
