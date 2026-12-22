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

    def test_every_personality_names_the_same_driver_class_and_probe_score(self):
        self.assertEqual({v["IOClass"] for v in self.p.values()}, {"NMXAudio"})
        self.assertEqual({k: v["IOProbeScore"] for k, v in self.p.items() if k != "HDAudioNVIDIA"},
                         {"HDAudio": 5000, "HDAudioDSPMode": 5000})

    def test_the_nvidia_personality_outbids_only_on_nvidia_hd_audio(self):
        # NVIDIA's HDMI/DP audio function is claimed by a higher score on NVIDIA's own vendor id only
        nv = self.p["HDAudioNVIDIA"]
        self.assertEqual((nv["IOPCIClassMatch"], nv["IOPCIMatch"], nv["IOProbeScore"]),
                         ("0x04030000&0xffff0000", "0x000010de&0x0000ffff", 300000))
        self.assertEqual(set(self.p), {"HDAudio", "HDAudioDSPMode", "HDAudioNVIDIA"})


if __name__ == "__main__":
    unittest.main()
