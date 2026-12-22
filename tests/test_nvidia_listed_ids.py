"""Field ids that are Turing or newer but were missing from the firmware table: 2189 (CMP 30HX) and 2D85."""
import unittest

from p1401 import nullmoth


def gpu(pid):
    return {"Manufacturer": "NVIDIA", "Device Type": "Discrete GPU", "Device ID": "10DE-" + pid}


class ListedIds(unittest.TestCase):
    def test_2189_and_2d85_are_supported(self):
        for pid in ("2189", "2D85"):
            self.assertTrue(nullmoth.supported(gpu(pid)), pid)

    def test_pre_turing_ids_stay_unsupported(self):
        for pid in ("0FC6", "128B", "1D01", "1401"):
            self.assertFalse(nullmoth.supported(gpu(pid)), pid)


if __name__ == "__main__":
    unittest.main()
