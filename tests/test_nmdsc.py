"""nmdsc (native/nmdsc): the DriverKit cache made on the machine from Apple's own file, without Python.

The native tool must write exactly what p1401/dsc_sign.py writes (the signer the Beta 7 kit's cache was made with), refuse
any base that is not the pinned one, refuse a patch whose old byte is not there, and refuse a patch list passed as one word
(it once applied only the first patch). The laydown makes the cache with it and the system installer keeps a cache that is
the recipe's file. Measured on the real 27.2 base: the output is byte-equal to the cache both reference machines run.
"""
import hashlib
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, ROOT)
from p1401 import dsc_sign  # noqa: E402

SRC = os.path.join(ROOT, "native", "nmdsc", "nmdsc.c")


def synthetic_cache(size=3 * 4096 + 123):
    """A small dyld cache shape: magic, one mapping, a signature offset at the end of the body."""
    b = bytearray(os.urandom(size))
    b[0:16] = b"dyld_v1  x86_64\0"
    struct.pack_into("<II", b, 16, 0x200, 1)          # mapping table offset, count
    struct.pack_into("<Q", b, 0x200 + 8, 0x1000)      # first mapping size = exec limit
    struct.pack_into("<QQ", b, 40, size, 0)           # signature offset = end of body, size 0
    return bytes(b)


@unittest.skipUnless(shutil.which("clang"), "needs clang to build the native tool")
class NativeSigner(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.mkdtemp(prefix="nmdsc-")
        cls.tool = os.path.join(cls.tmp, "nmdsc")
        subprocess.run(["clang", "-O2", "-o", cls.tool, SRC], check=True)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def run_tool(self, base, sha, *patches):
        out = os.path.join(self.tmp, "out")
        if os.path.exists(out):
            os.remove(out)
        r = subprocess.run([self.tool, base, out, sha, *patches], capture_output=True, text=True)
        return r, out

    def base(self, data):
        p = os.path.join(self.tmp, "base")
        open(p, "wb").write(data)
        return p, hashlib.sha256(data).hexdigest()

    def test_the_output_is_what_the_beta7_signer_writes(self):
        data = synthetic_cache()
        p, sha = self.base(data)
        r, out = self.run_tool(p, sha, "300:%d:%d" % (data[300], (data[300] + 8) % 256))
        self.assertEqual(r.returncode, 0, r.stderr)
        patched = bytearray(data)
        patched[300] = (data[300] + 8) % 256
        want = dsc_sign.sign_bytes(bytes(patched))
        got = open(out, "rb").read()
        self.assertEqual(got, want)
        self.assertEqual(r.stdout.strip(), hashlib.sha256(want).hexdigest())

    def test_a_base_that_is_not_the_pinned_one_is_refused_and_nothing_written(self):
        p, _sha = self.base(synthetic_cache())
        r, out = self.run_tool(p, "0" * 64)
        self.assertNotEqual(r.returncode, 0)
        self.assertFalse(os.path.exists(out))

    def test_a_patch_whose_old_byte_is_not_there_is_refused(self):
        data = synthetic_cache()
        p, sha = self.base(data)
        r, out = self.run_tool(p, sha, "300:%d:1" % ((data[300] + 1) % 256))
        self.assertNotEqual(r.returncode, 0)
        self.assertFalse(os.path.exists(out))

    def test_a_patch_list_passed_as_one_word_is_refused(self):
        data = synthetic_cache()
        p, sha = self.base(data)
        one = "300:%d:%d 301:%d:%d" % (data[300], data[300], data[301], data[301])
        r, out = self.run_tool(p, sha, one)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("bad patch", r.stderr)


class Wiring(unittest.TestCase):
    def test_the_laydown_makes_the_cache_with_nmdsc_and_checks_the_final_hash(self):
        s = open(os.path.join(ROOT, "kit", "laydown", "lay-down-27.sh")).read()
        self.assertIn('"$HERE/nmdsc" "$DKB" "$DKOUT" "$DKSHA" "${DKP[@]}"', s)
        self.assertIn('[ "$got" = "$DKFIN" ]', s)

    def test_the_system_installer_keeps_a_cache_that_is_the_recipes_file(self):
        s = open(os.path.join(ROOT, "kit", "system", "install-system.sh")).read()
        self.assertIn("final_sha256", s)
        self.assertIn("DriverKit cache: in place and the recipe's file; kept", s)

    def test_the_recipe_names_its_final_file(self):
        import json  # noqa: PLC0415
        r = json.load(open(os.path.join(ROOT, "kit", "system", "driverkit", "dsc-recipe.json")))
        self.assertEqual(len(r["final_sha256"]), 64)
        self.assertGreater(r["final_size"], r["base_size"])


if __name__ == "__main__":
    unittest.main()
