import hashlib
import os
import struct
import sys
import tempfile
import unittest

sys.path[0:0] = [os.path.join(os.path.dirname(__file__), "..", "tools", g) for g in ("build", "check", "corpus")]
sys.path.insert(0, os.path.dirname(__file__))
import dsc_header  # noqa: E402
import dsc_patch  # noqa: E402
from p1401 import dsc_sign  # noqa: E402
from test_dsc_header import make_cache  # noqa: E402


class Patch(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.a, self.b, self.out = (os.path.join(self.tmp, n) for n in ("apple", "kit", "out"))
        make_cache(self.a, pad=b"\0" * 8192)
        data = bytearray(open(self.a, "rb").read())
        # the planted patch: two body bytes (one in each dylib's range), plus the signature fields a re-sign rewrites
        data[0x1100], data[0x2100] = 0xAA, 0xBB
        data[48] = 7
        open(self.b, "wb").write(bytes(data))

    def test_recipe_holds_exactly_the_body_bytes_and_skips_the_signature_fields(self):
        rec = dsc_patch.make_recipe(self.a, self.b)
        self.assertEqual([(p["offset"], p["old"], p["new"]) for p in rec["patches"]], [(0x1100, 0, 0xAA), (0x2100, 0, 0xBB)])
        self.assertEqual([p["image"] for p in rec["patches"]], ["/System/A", "/System/B"])
        self.assertEqual(rec["base_sha256"], hashlib.sha256(open(self.a, "rb").read()).hexdigest())

    def test_right_old_bytes_are_patched_into_a_copy_and_the_copy_is_signed(self):
        rec = dsc_patch.make_recipe(self.a, self.b)
        before = open(self.a, "rb").read()
        sha = dsc_patch.apply_recipe(rec, self.a, self.out)
        out = open(self.out, "rb").read()
        self.assertEqual((out[0x1100], out[0x2100]), (0xAA, 0xBB))
        self.assertEqual(open(self.a, "rb").read(), before)                  # the source is never touched
        self.assertEqual(sha, hashlib.sha256(out).hexdigest())
        self.assertTrue(dsc_sign.check_bytes(out))                           # the signature covers the PATCHED body
        sig_off = struct.unpack_from("<Q", out, 40)[0]
        self.assertEqual(out[:sig_off][0x1100], 0xAA)

    def test_a_wrong_old_byte_refuses_and_writes_nothing(self):
        rec = dsc_patch.make_recipe(self.a, self.b)
        rec["patches"][1]["old"] = 0x55
        with self.assertRaises(ValueError) as caught:
            dsc_patch.apply_recipe(rec, self.a, self.out)
        self.assertIn("1 of 2 patch bytes", str(caught.exception))
        self.assertFalse(os.path.exists(self.out) or os.path.exists(self.out + ".part"))

    def test_a_source_that_is_not_the_recipes_base_is_refused(self):
        rec = dsc_patch.make_recipe(self.a, self.b)
        with self.assertRaises(ValueError) as caught:
            dsc_patch.apply_recipe(rec, self.b, self.out)       # the already-patched file
        self.assertIn("not the base", str(caught.exception))

    def test_an_unknown_resign_method_is_refused_and_writes_nothing(self):
        rec = dsc_patch.make_recipe(self.a, self.b)
        rec["resign"] = "something else"
        with self.assertRaises(ValueError):
            dsc_patch.apply_recipe(rec, self.a, self.out)
        self.assertFalse(os.path.exists(self.out) or os.path.exists(self.out + ".part"))

    def test_caches_of_different_builds_make_no_recipe(self):
        make_cache(self.b, uuid=b"\x22" * 16, pad=b"\0" * 8192)
        with self.assertRaises(ValueError):
            dsc_patch.make_recipe(self.a, self.b)

    def test_image_at_names_the_dylib_for_a_file_offset(self):
        d = dsc_header.describe(self.a)
        self.assertEqual(dsc_header.image_at(d, 0x100)[0], None)             # in the header, before the first dylib's address
        self.assertEqual(dsc_header.image_at(d, 0x2100)[0], "/System/B")


if __name__ == "__main__":
    unittest.main()
