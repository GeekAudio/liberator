"""macOS 15 audio fallback: when audio_fallback.py writes nmxaudio=1, NMXAudio must win the HD Audio controller from stock
AppleHDA, or AppleHDAController attaches and the AppleHDAEngine::init -> configureDSPForAppleHDAPathSet path of the
field panics (8 uploads, macOS 15.8.2, no alcid) still runs. The only mechanism in our code is the IOKit probe score of the
two personalities (NMXAudio's Info.plist, 5000, class 0403); sealed system kexts cannot be removed.

AppleHDA's own score is NOT in this repository and cannot be read offline on a Mac whose macOS has dropped AppleHDA. The
arm that needs it reads it from the AppleHDA.kext Info.plist named by NM_APPLEHDA_PLIST (any macOS 15 volume, e.g.
/System/Library/Extensions/AppleHDA.kext/Contents/Info.plist) and skips, saying so, when it is not given. The arms that need
nothing external check what this repository owns."""
import os
import plistlib
import unittest

from p1401 import audio_fallback

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NMX = os.path.join(ROOT, "realmac27", "audio", "NMXAudio")


def personalities(path):
    with open(path, "rb") as fh:
        return plistlib.load(fh)["IOKitPersonalities"]


class Outranks(unittest.TestCase):
    def test_nmxaudio_probes_every_class_0403_controller_and_only_when_enabled(self):
        hd = personalities(os.path.join(NMX, "Info.plist"))["HDAudio"]
        self.assertEqual(hd["IOPCIClassMatch"], "0x04030000&0xffff0000")      # the class AppleHDAController also matches
        with open(os.path.join(NMX, "nmx_audio_kext.cpp"), encoding="utf-8") as fh:
            src = fh.read()
        self.assertIn('PE_parse_boot_argn("nmxaudio"', src)                   # nmxaudio=1 is what turns the probe on at 15
        self.assertIn("return version_major >= 25;", src)                     # without it, macOS 15 stays on AppleHDA

    def test_the_boot_arg_the_probe_reads_is_the_one_the_fallback_writes(self):
        self.assertEqual(audio_fallback.ARG, "nmxaudio=1")

    def test_nmxaudio_probe_score_beats_apple_hda_controller(self):
        path = os.environ.get("NM_APPLEHDA_PLIST", "")
        if not path or not os.path.isfile(path):
            self.skipTest("set NM_APPLEHDA_PLIST to a macOS 15 AppleHDA.kext/Contents/Info.plist to measure AppleHDAController's "
                          "IOProbeScore; not measured offline")
        apple = [p for p in personalities(path).values()
                 if p.get("IOClass") == "AppleHDAController" or "HDAController" in str(p.get("IOClass", ""))]
        self.assertTrue(apple, "no AppleHDAController personality found in " + path)
        nmx = personalities(os.path.join(NMX, "Info.plist"))["HDAudio"]["IOProbeScore"]
        for p in apple:
            self.assertGreater(nmx, p.get("IOProbeScore", 0), p.get("IOClass"))


if __name__ == "__main__":
    unittest.main()
