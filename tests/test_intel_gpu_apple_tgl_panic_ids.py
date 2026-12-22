"""Field evidence (26 uploads, 2026-10-23..11-21): Apple's AppleIntelTGLGraphics panics in IntelAccelerator::probe with
"Failed to map Device ID: 0x<dev>8086 to GPU SKU" on Intel Xe iGPUs. Eight of the nine ids seen are Xe ids; every one
must be classified as having no Apple driver, so the build can name it. The ninth (3E96, Coffee Lake, macOS 12.6 with
-wegnoegpu) is not an Xe id and is not this table's business."""
import unittest

from p1401 import intel_gpu

SEEN = {"9A68": 7, "468B": 5, "A78B": 4, "9A49": 2, "9A60": 2, "46A3": 2, "A7A8": 2, "46A6": 1}   # id: uploads


def gpu(dev):
    return {"Manufacturer": "Intel", "Device ID": "8086-" + dev, "Device Type": "Integrated GPU"}


class TglPanicIds(unittest.TestCase):
    def test_every_id_seen_in_the_panics_is_classified_as_no_apple_driver(self):
        for dev in SEEN:
            with self.subTest(device=dev):
                c = intel_gpu.classify(gpu(dev))
                self.assertIsNotNone(c, dev)
                self.assertIn(c[1], (intel_gpu.WHATEVERXE, intel_gpu.NO_DRIVER))

    def test_negative_control_an_older_intel_id_is_not_claimed(self):
        self.assertIsNone(intel_gpu.classify(gpu("3E96")))


if __name__ == "__main__":
    unittest.main()
