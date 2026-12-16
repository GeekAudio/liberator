"""kit/driver_apple/install-apple.sh --dry-run against a fixture Tahoe, per real-Mac model class (MAC-M1..M4).

Everything is a fixture: a fake system volume with empty collections, a stand-in kmutil and ggmacho, and fake kexts in a
folder passed as --tahoe-ext. Nothing is installed and no Mac is read. What each arm proves is what the installer
decides from the model and the carried drivers; whether macOS 27 then runs those drivers is hardware, not tested here.
"""
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCRIPT = os.path.join(ROOT, "kit", "driver_apple", "install-apple.sh")
PLIST = ('<?xml version="1.0"?><plist version="1.0"><dict><key>CFBundleIdentifier</key><string>%s</string>'
         '<key>CFBundleExecutable</key><string>%s</string></dict></plist>')

WIFI = ("AirPortBrcmNIC", "com.apple.driver.AirPort.BrcmNIC")
SPI = ("AppleMultitouchSPI", "com.apple.driver.AppleMultitouchSPI")
AMD = ("AMDRadeonX4000", "com.apple.kext.AMDRadeonX4000")
INTEL = ("AppleIntelHD5000Graphics", "com.apple.driver.AppleIntelHD5000Graphics")


class Dry(unittest.TestCase):
    def setUp(self):
        self.t = tempfile.mkdtemp(prefix="iapple-")

    def tearDown(self):
        shutil.rmtree(self.t, ignore_errors=True)

    def run_model(self, model, kexts):
        t = self.t
        for d in ("sys/System/Library/KernelCollections", "sys/System/Library/Kernels", "data", "ext", "pay/payload"):
            os.makedirs(os.path.join(t, d), exist_ok=True)
        for f in ("KernelCollections/BootKernelExtensions.kc", "KernelCollections/SystemKernelExtensions.kc", "Kernels/kernel"):
            open(os.path.join(t, "sys/System/Library", f), "w").close()
        # A dry run links the collection too: create writes the IDs it was asked for, inspect -A prints them back.
        km = ('#!/bin/bash\nif [ "$1" = create ]; then out=""; ids=""; while [ $# -gt 0 ]; do case "$1" in -A) out=$2; shift;;'
              ' -b) ids="$ids $2"; shift;; esac; shift; done; printf "%s\\n" $ids > "$out"; exit 0; fi\n'
              'if [ "$1" = inspect ]; then while [ $# -gt 0 ]; do [ "$1" = -A ] && cat "$2"; shift; done; exit 0; fi\n'
              'echo com.apple.kpi.bsd\n')
        audio = os.path.join(t, "pay/payload/Library/Extensions/NMXAudio.kext/Contents")
        os.makedirs(audio, exist_ok=True)
        with open(os.path.join(audio, "Info.plist"), "w") as fh:
            fh.write(PLIST % ("com.nullmoth.NMXAudio", "NMXAudio"))
        for path, body in (("kmutil", km), ("pay/ggmacho", "#!/bin/bash\nexit 0\n")):
            with open(os.path.join(t, path), "w") as fh:
                fh.write(body)
            os.chmod(os.path.join(t, path), 0o755)
        open(os.path.join(t, "pay/MANIFEST"), "w").close()
        for name, bid in kexts:
            c = os.path.join(t, "ext", name + ".kext", "Contents")
            os.makedirs(os.path.join(c, "MacOS"), exist_ok=True)
            with open(os.path.join(c, "Info.plist"), "w") as fh:
                fh.write(PLIST % (bid, name))
            with open(os.path.join(c, "MacOS", name), "w") as fh:
                fh.write("x")
        env = dict(os.environ, GG_EFIKIND="mac")
        r = subprocess.run(["/bin/bash", SCRIPT, "--payload", t + "/pay", "--system", t + "/sys", "--data", t + "/data", "--dry-run",
                            "--kmutil", t + "/kmutil", "--tahoe-ext", t + "/ext", "--model", model,
                            "--gfx-ids", " ".join(b for _n, b in kexts), "--tahoe-build", "25G1", "--tahoe-version", "26.7"],
                           capture_output=True, text=True, env=env, timeout=120)
        return r.returncode, r.stdout + r.stderr

    # MAC-M1: Broadcom Wi-Fi
    def test_a_loaded_broadcom_wifi_driver_is_carried_and_the_report_says_it_is_untested(self):
        rc, out = self.run_model("MacPro6,1", [WIFI, AMD])
        self.assertEqual(rc, 0, out)
        self.assertIn("Wi-Fi drivers carried from this Mac's Tahoe: com.apple.driver.AirPort.BrcmNIC", out)
        self.assertIn("untested", out)

    def test_control_no_wifi_driver_loaded_means_no_wifi_line(self):
        rc, out = self.run_model("MacPro6,1", [AMD])
        self.assertEqual(rc, 0, out)
        self.assertNotIn("Wi-Fi drivers carried", out)

    # MAC-M2: legacy-GCN Macs
    def test_an_imac_with_amd_graphics_is_neither_t2_nor_spi_and_carries_the_amd_driver(self):
        for model in ("iMac15,1", "iMac17,1"):
            rc, out = self.run_model(model, [AMD])
            self.assertEqual(rc, 0, out)
            self.assertIn(f"a real Mac: {model}", out)
            self.assertNotIn("T2 chip", out)
            self.assertNotIn("SPI bus", out)
            self.assertIn("1 drivers that macOS 27 lacks", out)

    # MAC-M3: older Intel graphics need the user's own graphics patch on Tahoe first
    def test_a_haswell_mac_with_no_intel_graphics_driver_loaded_stops_and_names_the_patch(self):
        rc, out = self.run_model("Macmini7,1", [WIFI])
        self.assertEqual(rc, 1, out)
        self.assertIn("needs OCLP's graphics patch on Tahoe first", out)
        self.assertIn("Nothing was changed", out)

    def test_the_same_mac_with_an_intel_graphics_driver_loaded_goes_on(self):
        rc, out = self.run_model("Macmini7,1", [INTEL])
        self.assertEqual(rc, 0, out)
        self.assertNotIn("OCLP's graphics patch", out)

    # MAC-M4: SPI keyboards and T2
    def test_an_spi_mac_with_no_spi_driver_to_carry_is_refused_before_anything_changes(self):
        rc, out = self.run_model("MacBookPro13,1", [WIFI])
        self.assertEqual(rc, 1, out)
        self.assertIn("none of the drivers for that bus is among those to carry", out)
        self.assertIn("Nothing was changed", out)

    def test_an_spi_mac_with_the_spi_driver_among_those_carried_is_accepted(self):
        for model in ("MacBookPro13,1", "MacBookPro13,3", "MacBook9,1"):
            rc, out = self.run_model(model, [SPI, INTEL])   # with a graphics driver: the dry run now links
            self.assertEqual(rc, 0, f"{model}: {out}")
            self.assertIn("SPI bus", out)

    def test_2016_and_2017_macs_are_told_there_is_no_internal_audio_and_2015_ones_are_not(self):
        for model in ("MacBookPro13,3", "MacBookPro14,1", "MacBook9,1"):
            rc, out = self.run_model(model, [SPI, INTEL])
            self.assertEqual(rc, 0, out)
            self.assertIn("no driver for its internal speakers", out, model)
        for model in ("MacBookPro12,1", "MacPro6,1"):
            rc, out = self.run_model(model, [SPI, INTEL, AMD])
            self.assertNotIn("internal speakers", out, model)

    def test_the_model_classes_are_reported_for_t2_and_non_t2_2018_macs(self):
        rc, out = self.run_model("Macmini8,1", [AMD])
        self.assertEqual(rc, 0, out)
        self.assertIn("has an Apple T2 chip", out)
        rc, out = self.run_model("iMac19,1", [AMD])
        self.assertEqual(rc, 0, out)
        self.assertNotIn("T2 chip", out)


if __name__ == "__main__":
    unittest.main()
