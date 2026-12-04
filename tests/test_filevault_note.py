"""The Golden Gate done text tells a user who sets macOS 27 up as a new Mac to leave FileVault off.

Setup Assistant offers FileVault on a new Mac; a volume encrypted that way does not start on this kit (issue reports
from Beta 2). The note sits in the text shown when the run finishes."""
import pathlib
import unittest

HTML = (pathlib.Path(__file__).resolve().parents[1] / "mac/Resources/index.html").read_text()


class FileVaultNote(unittest.TestCase):
    def test_done_text_says_to_leave_filevault_off(self):
        done = HTML.split('id="ggprep"', 1)[1].split('data-done="', 1)[1].split('"', 1)[0]
        self.assertIn("FileVault off", done)
        self.assertIn("Restart and choose the macOS 27 volume", done)


if __name__ == "__main__":
    unittest.main()
