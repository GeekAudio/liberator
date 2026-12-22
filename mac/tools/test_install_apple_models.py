#!/usr/bin/env python3
"""install-apple.sh's model classes on the real Macs of the 2013-2019 range: the class line each model prints, and that an
SPI-bus Mac with no SPI driver to carry is stopped before anything is changed. Runs the real script against throwaway
volumes (the helpers of test_install_apple_pc.py); nothing outside a temporary folder is touched."""
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import test_install_apple_pc as base  # noqa: E402

arm = base.arm
SPIDRV = "com.apple.driver.AppleSPIKeyboardFixture"
AMD = "com.apple.kext.AMDRadeonX4000 com.apple.kext.AMDFramebuffer com.apple.kext.AMDSupport"
INTEL = "com.apple.driver.AppleIntelFramebufferAzul com.apple.driver.AppleIntelHD5000Graphics"


def dry(td, model, ids):
    return base.run(td, "--dry-run", kind="mac", model=model, ids=ids)[:2]


def main():
    with tempfile.TemporaryDirectory() as td:
        n = [0]

        def d(model, ids):
            n[0] += 1
            return dry(os.path.join(td, str(n[0])), model, ids)

        # M2: the legacy-GCN iMacs and the 15-inch MacBook Pro are neither T2 nor SPI, and carry their AMD drivers
        for model in ("iMac15,1", "iMac17,1", "MacBookPro11,5"):
            rc, out = d(model, f"{AMD} {INTEL}")
            arm(f"{model}: accepted, no T2 line, no SPI line, and its 3 AMD plus 2 Intel graphics drivers are counted to carry",
                rc == 0 and "Apple T2" not in out and "SPI bus" not in out and " 6 drivers that macOS 27 lacks" not in out
                and "5 drivers that macOS 27 lacks" in out, out)
        rc, out = d("iMac19,1", AMD)
        arm("iMac19,1 (2019, no T2): neither class line", rc == 0 and "Apple T2" not in out and "SPI bus" not in out, out)
        # M4: T2 models say so
        for model in ("MacBookPro13,3", "Macmini8,1", "iMac20,1", "MacBookPro15,1", "MacBookAir8,1"):
            rc, out = d(model, AMD)
            want_t2 = not model.startswith("MacBookPro13")
            arm(f"{model}: {'T2 line' if want_t2 else 'SPI line, not T2'}",
                rc in (0, 1) and (("Apple T2" in out) == want_t2) and (("SPI bus" in out) == (not want_t2) or rc == 1), out)
        # M4 SPI: with an SPI driver to carry the SPI Macs pass; without one they are stopped and nothing is changed
        for model in ("MacBookPro12,1", "MacBookPro13,1", "MacBook9,1", "MacBookPro14,1"):
            rc, out = d(model, f"{SPIDRV} {AMD} {INTEL}")
            arm(f"{model}: SPI line and accepted when an SPI driver is among those to carry", rc == 0 and "SPI bus" in out, out)
            rc, out = d(model, f"{AMD} {INTEL}")
            arm(f"{model}: control: with no SPI driver to carry it is stopped before any change",
                rc == 1 and "keyboard and trackpad would not work" in out and "Nothing was changed" in out, out)
        # M1: the Wi-Fi drivers of a Mac's Tahoe are carried and said
        WIFI = "com.apple.driver.AirPort.BrcmNIC com.apple.iokit.IO80211FamilyV2"
        rc, out = d("iMac15,1", f"{AMD} {WIFI}")
        arm("iMac15,1: its Tahoe's Broadcom Wi-Fi drivers are carried (5 drivers) and the line says 27's use of them is untested",
            rc == 0 and "5 drivers that macOS 27 lacks" in out and "Wi-Fi drivers carried from this Mac's Tahoe: com.apple.driver.AirPort.BrcmNIC "
            "com.apple.iokit.IO80211FamilyV2" in out and "untested" in out, out)
        rc, out = d("iMac15,1", AMD)
        arm("control: a Tahoe with no Wi-Fi driver loaded prints no Wi-Fi line", rc == 0 and "Wi-Fi drivers carried" not in out, out)
        # M3: an older-Intel-graphics Mac whose Tahoe has no Intel graphics driver loaded is stopped before any change
        HSW = "com.apple.driver.AppleIntelFramebufferAzul com.apple.driver.AppleIntelHD5000Graphics"
        for model in ("Macmini7,1", "Macmini6,2", "MacBookAir6,2", "MacBookPro11,2", "iMac14,2"):
            rc, out = d(model, HSW)
            arm(f"{model}: with the Intel graphics driver loaded on its Tahoe it passes the graphics check", rc == 0, out)
            rc, out = d(model, "com.apple.driver.AppleHDAFixture")
            arm(f"{model}: with none it is stopped, told to run OCLP's graphics patch on Tahoe first, nothing changed",
                rc == 1 and "needs OCLP's graphics patch on Tahoe first" in out and "Nothing was changed" in out, out)
        rc, out = d("iMac19,1", AMD)
        arm("control: a model with newer graphics is never stopped by the older-Intel check", rc == 0 and "OCLP's graphics patch" not in out, out)
        rc, out = d("iMac15,1", AMD)
        arm("control: a model off the SPI bus is never stopped by the SPI check", rc == 0 and "SPI bus" not in out, out)
    print("all passed" if not base.FAILS else f"{len(base.FAILS)} failed")
    return 1 if base.FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
