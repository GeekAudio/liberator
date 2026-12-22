"""RPL-S3: what the quirk rules do today for a Threadripper PRO workstation board (WRX80/WRX90) or a blank chipset.

The two AMD rules in p1401/policy.py switch SetupVirtualMap off unless the chipset is in AMD_SVM_ON, and switch
DevirtualiseMmio off unless it is in AMD_DEVMMIO_ON (TRX40/TRX50 only). A WRX80 or WRX90 board is in neither list, so
both quirks are turned off for it, exactly as for a Ryzen desktop board. These arms pin that behaviour so a later change
(matching WRX80|WRX90 by board name) shows up as a deliberate edit of this file. They do not say it is right: no boot log
from such a board is on disk.
"""
import os
import plistlib
import tempfile
import unittest

from p1401 import engine, policy


def run(chipset, svm=True, mmio=True, cpu="AMD"):
    with tempfile.TemporaryDirectory() as d:
        path = os.path.join(d, "config.plist")
        cfg = {"Booter": {"Quirks": {"SetupVirtualMap": svm, "DevirtualiseMmio": mmio}, "MmioWhitelist": []},
               "Kernel": {"Quirks": {}, "Add": []}, "NVRAM": {"Add": {}}, "PlatformInfo": {"Generic": {}},
               "DeviceProperties": {"Add": {}}, "UEFI": {"Quirks": {}}, "Misc": {"Boot": {}, "Security": {}}}
        with open(path, "wb") as fh:
            fh.write(plistlib.dumps(cfg))
        res = engine.BuildResult(ok=True, out_dir=d, macos_version="24.6.0", hardware={
            "CPU": {"Manufacturer": cpu}, "Motherboard": {"Chipset": chipset}, "GPU": {}})
        changes = policy.apply(path, res, engine.Policy())
        with open(path, "rb") as fh:
            q = plistlib.load(fh)["Booter"]["Quirks"]
        return q["SetupVirtualMap"], q["DevirtualiseMmio"], [c["rule"] for c in changes]


class WrxChipsetQuirks(unittest.TestCase):
    def test_wrx80_and_wrx90_are_treated_like_a_ryzen_desktop_board(self):
        for chipset in ("WRX80", "WRX90"):
            svm, mmio, rules = run(chipset)
            self.assertEqual((svm, mmio), (False, False), chipset)
            self.assertIn("amd-setupvirtualmap", rules)
            self.assertIn("amd-devirtualisemmio", rules)

    def test_a_blank_chipset_takes_the_same_path(self):
        self.assertEqual(run("")[:2], (False, False))

    def test_negative_control_trx40_keeps_devirtualisemmio_and_an_old_board_keeps_setupvirtualmap(self):
        self.assertEqual(run("TRX40")[1], True)
        self.assertEqual(run("X399")[0], True)

    def test_an_intel_cpu_is_untouched(self):
        self.assertEqual(run("WRX80", cpu="Intel")[:2], (True, True))


if __name__ == "__main__":
    unittest.main()
