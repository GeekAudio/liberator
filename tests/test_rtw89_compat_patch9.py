"""Compat patch -9 (BAR 0 through the bridge): additive ABI, Realtek personality and BAR 2 path untouched."""
import os
import pathlib
import re
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
PATCH = ROOT / "docs/rtw89-compat-ath-wifi-9.patch"
FILES = {"Daemon/compat/include/lkpi/host.h", "Daemon/rt/host_pci.c", "Daemon/rt/lkpi_pci.c", "Kexts/RTW89Bridge/RTW89Bridge.cpp",
         "Kexts/RTW89Bridge/rtw89bridge_abi.h", "Kexts/RTW89Bridge/rtwb.c", "Kexts/RTW89Bridge/rtwb.h"}


class Patch9(unittest.TestCase):
    text = PATCH.read_text()

    def added(self):
        return "\n".join(l[1:] for l in self.text.splitlines() if l.startswith("+") and not l.startswith("+++"))

    def removed(self):
        return [l[1:] for l in self.text.splitlines() if l.startswith("-") and not l.startswith("---")]

    def test_it_touches_exactly_these_files_and_not_the_realtek_personality(self):
        self.assertEqual(set(re.findall(r"^diff --git a/(\S+) b/\S+$", self.text, re.M)), FILES)
        self.assertNotIn("Info.plist", self.text)

    def test_the_old_info_selector_and_abi_word_are_not_changed(self):
        gone = "\n".join(self.removed())
        for kept in ("RTWB_ABI_VERSION     2u", "#define LKPI_HOST_INFO_N", "LKPI_HOST_ABI_VERSION     2u"):
            self.assertNotIn(kept, gone, kept)
        self.assertNotIn("\tRTWB_INFO_N\n", gone + "\n")           # the enumerator that closes the info enum stays
        self.assertIn("nout[RTWB_SEL_COUNT] = { RTWB_INFO_N, 1, 0, 0, 3, 0, 0, 1, RTWB_INFO2_N }", self.added())   # INFO keeps its 10 outputs
        self.assertIn("+\tRTWB_SEL_INFO2,\n \tRTWB_SEL_COUNT", self.text)   # appended right before COUNT: existing selectors keep their numbers
        self.assertIn("RTWB_ABI_VERSION_BAR0 3u", self.added())

    def test_the_realtek_bar2_refusal_text_and_floor_are_kept(self):
        add = self.added()
        self.assertIn('IOLog("RTW89Bridge: start refused — BAR2 %s\\n", fBar2 ? "shorter than 4 KiB" : "absent");', add)
        self.assertIn("if (!bar2Opt && (!fBar2 || fBar2->getLength() < 0x1000))", add)
        for key in ("rtwb-bar0", "rtwb-bar2-optional"):
            self.assertIn(f'getProperty("{key}")', add)

    def test_an_abi_3_daemon_refuses_an_abi_2_kext_with_one_message(self):
        add = self.added()
        self.assertIn("bridge kext speaks ABI 2 (no BAR 0 support)", add)
        self.assertIn("return -EPROTO;", add)

    def test_pci_iomap_of_bar_2_keeps_its_own_branch(self):
        add = self.added()
        self.assertIn("if (bar == 0) {", add)
        self.assertNotIn("if (bar == 2)", add)

    def test_the_mediatek_personality_is_in_the_doc_commented_out_and_not_in_the_patch(self):
        doc = (ROOT / "docs/bar0-bridge-plan.md").read_text()
        self.assertIn("<!--\n<key>RTW89BridgeMediaTek</key>", doc)
        self.assertNotIn("14c3", self.text)

    def test_it_applies_on_top_of_patch_8(self):
        tree = os.environ.get("NULLMOTH_RTW89") or str(pathlib.Path.home() / "Work/nullmoth/rtw89-macos")
        if not (pathlib.Path(tree) / ".git").exists():
            self.skipTest("no rtw89 checkout")
        with tempfile.TemporaryDirectory() as d:
            r = subprocess.run(["git", "clone", "-q", "--local", "-b", "b8/compat-ath-wifi", tree, d], capture_output=True, text=True)
            if r.returncode:
                self.skipTest("branch b8/compat-ath-wifi not present")
            r = subprocess.run(["git", "-C", d, "apply", "--check", str(PATCH)], capture_output=True, text=True)
            if r.returncode:
                # The branch moves on: once the bridge commit that carries this patch is in, the patch no longer applies
                # forward. It must then reverse-apply cleanly (the branch holds exactly these hunks); a patch that is
                # broken, or that the branch only half holds, fails both ways.
                rev = subprocess.run(["git", "-C", d, "apply", "--check", "-R", str(PATCH)], capture_output=True, text=True)
                self.assertEqual(rev.returncode, 0, "applies neither forward nor in reverse: " + r.stderr)
            else:
                self.assertEqual(r.returncode, 0, r.stderr)


if __name__ == "__main__":
    unittest.main()
