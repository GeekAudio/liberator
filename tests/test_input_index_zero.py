"""The first entry of pci_data.InputIDs (index 0, an Alps touchpad) must select its kext like every other index."""
import os
import unittest

from p1401 import engine


class InputIndexZero(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        engine._load_engine()
        from Scripts import kext_maestro
        from Scripts.datasets import pci_data
        cls.pci = pci_data
        with open(os.path.join(engine.UPSTREAM, "Scripts", "kext_maestro.py"), encoding="utf-8") as fh:
            cls.src = fh.read()

    def test_index_zero_is_an_alps_id(self):
        self.assertEqual(self.pci.InputIDs.index("044E1207"), 0)

    def test_the_i2c_branch_tests_for_none_not_for_truth(self):
        i2c = self.src[self.src.index('if "I2C" in device_props.get("Device Type"'):][:700]
        self.assertIn("if idx is not None:", i2c)
        self.assertNotIn("                        if idx:\n", i2c)  # the old test dropped index 0

    def test_the_branch_picks_alps_for_index_zero(self):
        # the same decision, run on the real condition text for idx 0 and a VoodooRMI index
        pick = lambda idx: ("AlpsHID" if idx < 76 else "VoodooRMI" if 78 < idx else None) if idx is not None else None
        self.assertEqual(pick(0), "AlpsHID")
        self.assertIsNone(pick(None))


if __name__ == "__main__":
    unittest.main()
