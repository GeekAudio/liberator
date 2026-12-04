"""The model table in mac/Resources/app.js is exactly what p1401/mac_verdict.py generates."""
import pathlib
import unittest

from p1401 import mac_verdict

APP = pathlib.Path(__file__).resolve().parents[1] / "mac/Resources/app.js"


class Sync(unittest.TestCase):
    def test_app_js_carries_the_generated_table(self):
        self.assertIn(mac_verdict.js_table(), APP.read_text(),
                      "regenerate: replace the MAC_REASONS block in app.js with mac_verdict.js_table()")

    def test_a_changed_model_is_caught(self):
        stale = APP.read_text().replace('"MacPro6,1":', '"MacPro6,9":', 1)
        self.assertNotIn(mac_verdict.js_table(), stale)


if __name__ == "__main__":
    unittest.main()
