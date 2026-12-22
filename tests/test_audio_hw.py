"""AUD-A4: the notice for PCs whose speakers sit behind a DSP, from fixtures (one SOF-mode, one ACP-only, one normal)."""
import unittest

from p1401 import audio_hw


def fn(did, cls, bus="PCI"):
    return {"name": "audio", "Bus Type": bus, "Device ID": did, "PCI Class": cls}


class Audio(unittest.TestCase):
    def test_sof_mode_intel_laptop_gets_the_dsp_notice(self):
        n = audio_hw.notes({"Sound": [fn("8086-51CA", "0401")]})
        self.assertEqual(n, [audio_hw.NOTE_DSP])
        self.assertTrue(n[0].startswith("Audio:"))
        self.assertIn("may not work", n[0])

    def test_acp_only_amd_laptop_gets_the_acp_notice(self):
        self.assertEqual(audio_hw.notes({"Sound": [fn("1022-15E2", "0480")]}), [audio_hw.NOTE_ACP])

    def test_a_normal_pc_gets_nothing(self):
        self.assertEqual(audio_hw.notes({"Sound": [fn("8086-A348", "0403")]}), [])
        self.assertEqual(audio_hw.notes({"Sound": [fn("1022-15E3", "0403")]}), [])

    def test_a_dsp_function_beside_a_real_hda_controller_gets_nothing(self):
        # the BIOS HD Audio option on: both functions can be listed, and the 0403 one works
        self.assertEqual(audio_hw.notes({"Sound": [fn("8086-51CA", "0401"), fn("8086-51C8", "0403")]}), [])
        self.assertEqual(audio_hw.notes({"Sound": [fn("1022-15E2", "0480"), fn("1022-15E3", "0403")]}), [])

    def test_nvidia_hdmi_audio_does_not_hide_the_intel_dsp(self):
        n = audio_hw.notes({"Sound": [fn("10DE-228B", "0403"), fn("8086-51CA", "0401")]})
        self.assertEqual(n, [audio_hw.NOTE_DSP])

    def test_a_report_without_any_audio_evidence_gets_nothing(self):
        self.assertEqual(audio_hw.notes({"Sound": [{"name": "Realtek", "Bus Type": "HDAUDIO", "Device ID": "10EC-0256"}]}), [])
        self.assertEqual(audio_hw.notes({}), [])
        self.assertEqual(audio_hw.notes({"Sound": [{"Bus Type": "PCI", "Device ID": "8086-51CA"}]}), [])
        self.assertEqual(audio_hw.notes({"Sound": [{"Bus Type": "USB", "Device ID": "0D8C-0014"}]}), [])

    def test_windows_scan_smart_sound_driver_without_an_hd_audio_codec(self):
        n = audio_hw.notes({"Sound": [{"name": "Smart Sound", "Bus Type": "INTELAUDIO", "Device ID": "10EC-0256"}]})
        self.assertEqual(n, [audio_hw.NOTE_DSP])

    def test_windows_scan_acp_only(self):
        n = audio_hw.notes({"Sound": [{"name": "ACP", "Bus Type": "ACP", "Device": "x"}, {"Bus Type": "USB", "Device ID": "1-2"}]})
        self.assertEqual(n, [audio_hw.NOTE_ACP])

    def test_windows_scan_with_an_hd_audio_codec_beside_them_gets_nothing(self):
        self.assertEqual(audio_hw.notes({"Sound": [{"Bus Type": "ACP"}, {"Bus Type": "HDAUDIO", "Device ID": "10EC-0256"}]}), [])
        self.assertEqual(audio_hw.notes({"Sound": [{"Bus Type": "INTELAUDIO"}, {"Bus Type": "HDAUDIO", "Device ID": "10EC-0256"}]}), [])

    def test_hex_prefixed_class_and_lower_case_are_read(self):
        self.assertEqual(audio_hw.notes({"Sound": [fn("8086-51ca", "0x0401")]}), [audio_hw.NOTE_DSP])

    def test_the_windows_scan_dict_shape_is_read(self):
        n = audio_hw.notes({"Sound": {"Smart Sound": {"Bus Type": "INTELAUDIO", "Device ID": "10EC-0256"}}})
        self.assertEqual(n, [audio_hw.NOTE_DSP])
        self.assertEqual(audio_hw.notes({"Sound": {"Realtek": {"Bus Type": "HDAUDIO"}, "Smart": {"Bus Type": "INTELAUDIO"}}}), [])

    def test_probe_audio_functions_key_is_read(self):
        self.assertEqual(audio_hw.notes({"Audio Functions": [fn("8086-51CA", "0401")]}), [audio_hw.NOTE_DSP])
        self.assertEqual(audio_hw.notes({"Audio Functions": [fn("8086-51CA", "0401"), fn("8086-51C8", "0403")]}), [])


if __name__ == "__main__":
    unittest.main()
