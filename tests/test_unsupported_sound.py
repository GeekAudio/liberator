"""The note for a sound device macOS cannot drive does not send the user to "the motherboard's main audio" when the
lost device IS the PC's only sound device (field: Senary 14F1-1F87 on 71 PCs, AMD 1022-15E2 on 84)."""
import unittest

from p1401 import unsupported


def notes(report, disabled):
    return unsupported.notes(report, disabled, {}, "25.0.0")


class OnlySoundDevice(unittest.TestCase):
    ONLY = {"Sound": {"Senary Audio": {"Device ID": "14F1-1F87"}}}

    def test_the_only_codec_says_there_is_no_built_in_sound(self):
        n = notes(self.ONLY, {"Sound: Senary Audio": {"Device ID": "14F1-1F87"}})
        self.assertEqual(len(n), 1)
        self.assertIn("no built-in sound", n[0])
        self.assertIn("14F1-1F87", n[0])
        self.assertIn("USB audio", n[0])
        self.assertNotIn("motherboard", n[0])

    def test_with_another_sound_device_it_still_points_there(self):
        rep = {"Sound": {"Senary Audio": {"Device ID": "14F1-1F87"}, "Realtek Audio": {"Device ID": "10EC-0899"}}}
        n = notes(rep, {"Sound: Senary Audio": {"Device ID": "14F1-1F87"}})
        self.assertIn("motherboard", n[0])
        self.assertNotIn("no built-in sound", n[0])

    def test_hdmi_audio_alone_is_also_said_plainly(self):
        rep = {"Sound": {"NVIDIA High Definition Audio": {"Device ID": "10DE-00A7"}}}
        n = notes(rep, {"Sound: NVIDIA High Definition Audio": {"Device ID": "10DE-00A7"}})
        self.assertIn("no built-in sound", n[0])

    def test_two_lost_devices_and_nothing_left_both_say_no_built_in_sound(self):
        rep = {"Sound": {"A": {"Device ID": "14F1-1F87"}, "B": {"Device ID": "1022-15E2"}}}
        n = notes(rep, {"Sound: A": {"Device ID": "14F1-1F87"}, "Sound: B": {"Device ID": "1022-15E2"}})
        self.assertEqual(sum("no built-in sound" in x for x in n), 2)


if __name__ == "__main__":
    unittest.main()
