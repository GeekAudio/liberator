import hashlib
import json
import os
import struct
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[0:0] = [os.path.join(HERE, "..", "tools", g) for g in ("build", "check", "corpus")]
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, ".."))
from p1401 import dsc_sign  # noqa: E402
from test_dsc_header import make_cache  # noqa: E402

KIT_CACHE = os.environ.get("NMX_KIT_DSC", "")      # the Beta 7 kit's cache, when this machine has it
RECIPE = os.path.join(HERE, "..", "kit", "system", "driverkit", "dsc-recipe.json")


class Sign(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.p = os.path.join(self.tmp, "c")
        make_cache(self.p, pad=b"\0" * 8192)

    def test_signature_layout_hashes_every_page_and_pads_to_16k(self):
        out = dsc_sign.sign_bytes(open(self.p, "rb").read())
        sig_off = struct.unpack_from("<Q", out, 40)[0]
        sig = out[sig_off:]
        self.assertEqual(struct.unpack_from(">I", sig, 0)[0], 0xFADE0CC0)
        self.assertEqual(len(sig) % 16384, 0)
        self.assertEqual(struct.unpack_from("<Q", out, 48)[0], len(sig))
        body = out[:sig_off]
        self.assertIn(hashlib.sha256(body[4096:8192]).digest(), sig)        # a page hash is in there
        self.assertIn(hashlib.sha256(struct.pack(">III", 0xFADE0C01, 12, 0)).digest(), sig)    # the empty-requirements special slot

    def test_a_signed_file_checks_and_any_changed_body_byte_makes_it_fail(self):
        out = bytearray(dsc_sign.sign_bytes(open(self.p, "rb").read()))
        self.assertTrue(dsc_sign.check_bytes(bytes(out)))
        out[0x2000] ^= 1
        self.assertFalse(dsc_sign.check_bytes(bytes(out)))

    def test_the_signature_size_field_is_hashed_at_its_final_value(self):
        data = bytearray(open(self.p, "rb").read())
        struct.pack_into("<Q", data, 48, 65536)               # Apple's value; the result must still verify with the new one
        self.assertTrue(dsc_sign.check_bytes(dsc_sign.sign_bytes(bytes(data))))

    def test_a_file_that_is_not_a_cache_is_refused(self):
        with self.assertRaises(ValueError):
            dsc_sign.sign_bytes(b"MZ" + bytes(600))

    @unittest.skipUnless(KIT_CACHE and os.path.isfile(KIT_CACHE), "set NMX_KIT_DSC to the kit's cache to run this arm")
    def test_it_reproduces_the_beta7_kits_own_signature_byte_for_byte(self):
        data = open(KIT_CACHE, "rb").read()
        self.assertTrue(dsc_sign.check_bytes(data))
        apples_header = bytearray(data)                       # the same body with Apple's smaller size field: signing still gives the kit's bytes
        struct.pack_into("<Q", apples_header, 48, 65536)
        self.assertEqual(dsc_sign.sign_bytes(bytes(apples_header)), data)


class KitRecipe(unittest.TestCase):
    def test_the_recipe_in_the_kit_matches_the_pin_and_is_eight_vtable_shifts_in_libdyld(self):
        import p1401.apple_fetch as af
        rec = json.load(open(RECIPE))
        pin = af.ITEMS["dyld_shared_cache_x86_64"]["pin_by_build"]["UniversalMac_27.2_26B123_Restore.ipsw"]
        self.assertEqual(rec["base_sha256"], pin)
        self.assertEqual(rec["resign"], "dsc_sign")
        self.assertEqual(len(rec["patches"]), 8)
        for p in rec["patches"]:
            self.assertEqual(p["new"], p["old"] + 8)
            self.assertEqual(p["image"], "/System/DriverKit/usr/lib/system/libdyld.dylib")
        self.assertEqual([p["offset"] for p in rec["patches"]], sorted(p["offset"] for p in rec["patches"]))

    @unittest.skipUnless(KIT_CACHE and os.path.isfile(KIT_CACHE), "set NMX_KIT_DSC to the kit's cache to run this arm")
    def test_every_new_byte_is_what_the_kits_cache_holds(self):
        data = open(KIT_CACHE, "rb").read()
        for p in json.load(open(RECIPE))["patches"]:
            self.assertEqual(data[p["offset"]], p["new"], p)


if __name__ == "__main__":
    unittest.main()
