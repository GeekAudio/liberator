"""AUD-A4 (DSP-mode audio notice) and AUD-A6 (codec without a layout on macOS 15), decided from the scan alone."""
import unittest
from types import SimpleNamespace as NS

from p1401 import audio_notice

HDA = {"Realtek(R) Audio": {"Bus Type": "HDAUDIO", "Codec ID": "10EC-0256", "Device ID": "8086-51C8"}}
SST = {"Intel(R) Smart Sound Technology (Intel(R) SST) Audio Controller": {"Bus Type": "PCI", "Device ID": "8086-51CA"}}
ACP = {"AMD Audio CoProcessor": {"Bus Type": "PCI", "Device ID": "1022-15E2"}}
HDMI = {"NVIDIA High Definition Audio": {"Bus Type": "PCI", "Device ID": "10DE-228B"}}


def rep(*parts):
    s = {}
    for p in parts:
        s.update(p)
    return {"Sound": s}


class DspNotice(unittest.TestCase):
    def test_dsp_function_alone_says_the_audio_may_not_work_and_names_the_ways_out(self):
        n = audio_notice.dsp_notice(rep(SST))
        self.assertIn("may not work", n)
        for way in ("BIOS", "USB audio adapter", "Bluetooth"):
            self.assertIn(way, n)

    def test_amd_acp_only_is_recognised_by_id(self):
        self.assertIn("DSP function", audio_notice.dsp_notice(rep({"Audio device": {"Device ID": "1022-15E2", "Bus Type": "PCI"}})))
        self.assertIn("DSP function", audio_notice.dsp_notice(rep(ACP)))

    def test_dsp_beside_a_working_codec_only_warns_about_the_microphone(self):
        n = audio_notice.dsp_notice(rep(SST, HDA))
        self.assertIn("microphone", n)
        self.assertNotIn("may not work.", n.split("microphone")[0])
        self.assertNotIn("BIOS", n)

    def test_dsp_beside_only_gpu_hdmi_audio_still_counts_as_no_codec(self):
        self.assertIn("no HD Audio codec", audio_notice.dsp_notice(rep(SST, HDMI)))

    def test_negative_controls_a_normal_codec_and_an_empty_scan_get_no_notice(self):
        self.assertIsNone(audio_notice.dsp_notice(rep(HDA)))
        self.assertIsNone(audio_notice.dsp_notice({}))
        self.assertIsNone(audio_notice.dsp_notice({"Sound": {}}))


class CodecWithoutKext(unittest.TestCase):
    def k(self, **on):
        return [NS(name=n, checked=c) for n, c in on.items()]

    def test_macos15_codec_with_no_audio_kext_is_told(self):
        n = audio_notice.codec_without_kext_notice(rep(HDA), self.k(AppleALC=False), 24)
        self.assertIn("no layout", n)
        self.assertIn("10EC-0256", n)
        self.assertIn("NMXAudio", n)                 # the fallback audio_fallback.py turns on
        self.assertIn("nmxaudio=1", n)
        self.assertNotIn("silent", n)

    def test_the_notice_agrees_with_the_fallback_it_describes(self):
        from p1401 import audio_fallback
        hw = rep(HDA)
        self.assertTrue(audio_fallback.wants_fallback(hw, set(), 24))
        self.assertIn("nmxaudio=1", audio_notice.codec_without_kext_notice(hw, self.k(AppleALC=False), 24))
        # macOS 14 and older: no fallback is written, so the notice keeps saying the audio will be silent
        self.assertFalse(audio_fallback.wants_fallback(hw, set(), 23))
        self.assertIn("silent", audio_notice.codec_without_kext_notice(hw, self.k(AppleALC=False), 23))

    def test_applealc_selected_or_macos26_or_no_codec_says_nothing(self):
        self.assertIsNone(audio_notice.codec_without_kext_notice(rep(HDA), self.k(AppleALC=True), 24))
        self.assertIsNone(audio_notice.codec_without_kext_notice(rep(HDA), self.k(AppleALC=False), 25))
        self.assertIsNone(audio_notice.codec_without_kext_notice(rep(SST), self.k(AppleALC=False), 24))


if __name__ == "__main__":
    unittest.main()
