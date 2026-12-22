"""diskpart's exit code is turned into a sentence the user can act on, for the common Windows errors it returns."""
import unittest

from p1401.usbwriter import _diskpart_failure, _win32_code


class DiskpartText(unittest.TestCase):
    def test_the_windows_number_is_read_from_both_forms(self):
        self.assertEqual(_win32_code(0x80070020), 32)
        self.assertEqual(_win32_code(-2147024864), 32)   # the same value as a signed 32-bit number
        self.assertEqual(_win32_code(121), 121)
        self.assertIsNone(_win32_code(0x80040005), "a different facility is not a Windows error number")

    def test_each_known_error_gets_its_own_advice(self):
        # the plain Windows number uses the by-meaning table; the 0x8007xxxx form uses the field-census table where it has
        # the code (its text and "diskpart 0x..." shape), and falls back to the by-meaning table for the rest
        want = {19: ("write-protected", "write-protected"), 21: ("not ready", "not ready"),
                32: ("Another program has the stick open", "Another program has the stick open"),
                121: ("did not answer in time", "took too long to answer"), 1117: ("failing", "failing"),
                1167: ("unplugged", "unplugged")}
        for code, (words, hwords) in want.items():
            text = _diskpart_failure(code, "DiskPart said x")
            self.assertIn(words, text, (code, text))
            self.assertIn("diskpart exit", text)
            self.assertIn("DiskPart said x", text)
            text = _diskpart_failure(0x80070000 | code, "DiskPart said x")
            self.assertIn(hwords, text, (hex(0x80070000 | code), text))
            self.assertIn("DiskPart said x", text)

    def test_plain_exit_5_is_access_denied_like_the_hresult(self):
        self.assertIn("write-protected", _diskpart_failure(5, ""))

    def test_an_unknown_code_keeps_the_bare_form(self):
        text = _diskpart_failure(2, "The system cannot find the file specified.")
        self.assertTrue(text.startswith("Windows could not erase the stick (diskpart exit 2)"), text)

    def test_the_negative_control_fires(self):
        # a code that is not in the table must not borrow another code's advice
        self.assertNotIn("not ready", _diskpart_failure(22, ""))


if __name__ == "__main__":
    unittest.main()
