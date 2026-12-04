"""Every researched Mac model has an honest verdict, and the 32-bit gate stops the machines that cannot start the installer."""
import unittest

from p1401 import mac_verdict as mv

CODES = {"proven", "gpu-swap", "cannot", "no-metal", "t2-untested", "spi-untested", "driver-carry-untested"}


class MacVerdict(unittest.TestCase):
    def test_every_model_has_a_verdict_and_a_reason(self):
        self.assertEqual(len(mv.MODELS), 121)
        for m in mv.MODELS:
            code, why = mv.verdict(m)
            self.assertIn(code, CODES, m)
            self.assertGreater(len(why), 20, m)

    def test_only_the_measured_mac_is_proven(self):
        self.assertEqual([m for m in mv.MODELS if mv.verdict(m)[0] == "proven"], ["MacPro6,1"])

    def test_known_classes(self):
        v = lambda m: mv.verdict(m)[0]  # noqa: E731
        self.assertEqual(v("MacBook1,1"), "cannot")       # Yonah
        self.assertEqual(v("MacBook2,1"), "cannot")       # Conroe, no SSE4.1
        self.assertEqual(v("MacPro5,1"), "gpu-swap")
        self.assertEqual(v("MacBook4,1"), "no-metal")     # Penryn, GMA X3100
        self.assertEqual(v("iMac12,1"), "no-metal")       # Sandy Bridge
        self.assertEqual(v("iMac7,1"), "cannot")          # core2 without SSE4.1

    def test_nothing_unproven_claims_to_work(self):
        for m in mv.MODELS:
            code, why = mv.verdict(m)
            if code != "proven":
                self.assertNotIn("runs the newest macOS", why, m)

    def test_32bit_gate(self):
        for m in ("MacBook1,1", "MacBookPro1,1", "Macmini1,1", "iMac4,1"):
            self.assertIn("32-bit", mv.boot_gate(m), m)
        for m in ("MacPro1,1", "MacPro2,1"):
            self.assertIn("32-bit EFI", mv.boot_gate(m), m)
        for m in ("MacPro5,1", "MacPro6,1", "MacBook4,1", "iMac12,1"):
            self.assertIsNone(mv.boot_gate(m), m)

    def test_gate_covers_every_yonah_model(self):
        yonah = [m for m, r in mv.MODELS.items() if r[0] == "yonah"]
        self.assertEqual(len(yonah), 6)
        self.assertTrue(all(mv.boot_gate(m) for m in yonah))

    def test_table_has_one_row_per_model(self):
        self.assertEqual(len(mv.table()), len(mv.MODELS))
        self.assertEqual(len({r[0] for r in mv.table()}), len(mv.MODELS))

    def test_js_table_is_stable_and_names_every_model(self):
        js = mv.js_table()
        self.assertEqual(js, mv.js_table())
        for m in mv.MODELS:
            self.assertIn('"%s"' % m, js)


if __name__ == "__main__":
    unittest.main()
