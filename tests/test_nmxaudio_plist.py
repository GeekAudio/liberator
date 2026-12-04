"""NMXAudio's Info.plist: the HD Audio personality (class 0403) and, for Intel controllers that run in DSP mode, a second
personality for class 0401 limited to vendor 8086. Both bind the same class and must stay valid property-list XML."""
import os
import plistlib
import unittest

PLIST = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "realmac27", "audio", "NMXAudio", "Info.plist")


class NmxAudioPlist(unittest.TestCase):
    def setUp(self):
        with open(PLIST, "rb") as fh:
            self.p = plistlib.load(fh)["IOKitPersonalities"]

    def test_the_hd_audio_personality_is_unchanged(self):
        hd = self.p["HDAudio"]
        self.assertEqual(hd["IOPCIClassMatch"], "0x04030000&0xffff0000")
        self.assertNotIn("IOPCIMatch", hd)

    def test_a_second_personality_matches_class_0401_from_intel_only(self):
        dsp = self.p["HDAudioDSPMode"]
        self.assertEqual(dsp["IOPCIClassMatch"], "0x04010000&0xffff0000")
        self.assertEqual(dsp["IOPCIMatch"], "0x00008086&0x0000ffff")
        self.assertEqual((dsp["IOClass"], dsp["IOProviderClass"], dsp["CFBundleIdentifier"]),
                         ("NMXAudio", "IOPCIDevice", "com.nullmoth.NMXAudio"))

    def test_both_personalities_name_the_same_driver_class_and_probe_score(self):
        self.assertEqual({v["IOClass"] for v in self.p.values()}, {"NMXAudio"})
        self.assertEqual({v["IOProbeScore"] for v in self.p.values()}, {5000})


if __name__ == "__main__":
    unittest.main()
