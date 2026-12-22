"""FLD-A2-2 / FLD-A2-3: diskpart's retry for a just-released stick, and finding the stick again after it was renumbered.

_diskpart runs `diskpart /s` and, on a non-zero exit, waits and tries again up to three times. When the failure is
0x80070005 (access denied) and the script selects a disk, it lets go of that disk (release) before the next try. These
arms stand in for the process and the clock, so nothing here needs Windows or a stick.
"""
import subprocess
import unittest
from unittest.mock import patch

from p1401 import usbwriter

SCRIPT = "select disk 3\nclean\n"


def proc(code, out=""):
    return subprocess.CompletedProcess(["diskpart"], code, stdout=out, stderr="")


def run(codes, script=SCRIPT):
    calls = {"runs": 0, "release": [], "sleep": 0}
    seq = list(codes)

    def fake_run(*a, **k):
        calls["runs"] += 1
        return seq.pop(0) if seq else seq_last[0]
    seq_last = [codes[-1]]
    with patch.object(usbwriter.subprocess, "run", side_effect=fake_run), \
         patch.object(usbwriter, "_system_tool", return_value="diskpart.exe"), \
         patch.object(usbwriter, "release", side_effect=lambda n: calls["release"].append(n)), \
         patch.object(usbwriter.time, "sleep", side_effect=lambda s: calls.__setitem__("sleep", calls["sleep"] + 1)):
        try:
            usbwriter._diskpart(script)
            err = None
        except usbwriter.UsbError as e:
            err = str(e)
    return calls, err


class DiskpartRetry(unittest.TestCase):
    def test_access_denied_then_success_releases_the_disk_once_and_succeeds(self):
        calls, err = run([proc(0x80070005, "Access is denied"), proc(0)])
        self.assertIsNone(err)
        self.assertEqual(calls["release"], [3])
        self.assertEqual(calls["runs"], 2)
        self.assertEqual(calls["sleep"], 1)

    def test_access_denied_every_time_stops_with_the_write_protect_advice_after_four_runs(self):
        calls, err = run([proc(0x80070005, "Access is denied")] * 4)
        self.assertEqual(calls["runs"], 4)
        self.assertEqual(calls["release"], [3, 3, 3])
        self.assertIn("write-protected", err)
        self.assertIn("0x80070005", err)

    def test_negative_control_another_failure_retries_but_does_not_release(self):
        calls, err = run([proc(0x80070057, "bad"), proc(0)])
        self.assertIsNone(err)
        self.assertEqual(calls["release"], [])

    def test_a_script_without_a_disk_selection_is_not_released(self):
        calls, err = run([proc(0x80070005, "x"), proc(0)], script="rescan\n")
        self.assertIsNone(err)
        self.assertEqual(calls["release"], [])


class Renumbered(unittest.TestCase):
    DISK = {"Number": 3, "SerialNumber": "ABC", "Size": 16 * 2**30, "FriendlyName": "Flash"}

    def number(self, ps_out):
        with patch.object(usbwriter.platform, "system", return_value="Windows"), \
             patch.object(usbwriter, "_ps", return_value=ps_out), patch.object(usbwriter.time, "sleep"):
            return usbwriter.current_number(self.DISK)

    def test_a_new_number_is_followed(self):
        self.assertEqual(self.number("NUMBER=5\n"), 5)

    def test_when_nothing_identifies_the_stick_the_write_stops(self):
        # the picked number may name another disk after a renumbering: it is never erased unchecked
        # (tests/test_usb_disk_renumbered.py holds the arms that fail on the old guessing writer)
        for out in ("", "NUMBER=\n"):
            with self.assertRaises(usbwriter.UsbError):
                self.number(out)

    def test_off_windows_the_number_is_unchanged(self):
        with patch.object(usbwriter.platform, "system", return_value="Linux"):
            self.assertEqual(usbwriter.current_number(self.DISK), 3)


if __name__ == "__main__":
    unittest.main()
