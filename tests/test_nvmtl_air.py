"""Guard the single-image change and optionally run both real implementations."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

from tools.build import nvmtl_air as gl


class AirLookup(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.work = Path(tmp.name)

    def test_unknown_version_and_existing_output_are_refused(self):
        source = self.work / "source.bundle"
        program = source / gl.PROGRAM
        program.parent.mkdir(parents=True)
        program.write_bytes(b"other version")
        output = self.work / "NVMTLDriver.bundle"
        with self.assertRaisesRegex(ValueError, "SHA-256"):
            gl.stage(source, output)
        self.assertFalse(output.exists())
        for unsafe in (source, source / "inside.bundle", self.work):
            with self.subTest(path=unsafe), self.assertRaisesRegex(ValueError, "output directory"):
                gl.stage(source, unsafe)
        self.assertEqual(program.read_bytes(), b"other version")

    @unittest.skipUnless(shutil.which("clang") and shutil.which("llvm-objcopy"), "requires LLVM")
    def test_assembly_layout(self):
        code, table = gl.assemble(self.work)
        self.assertEqual(len(code), 239)
        self.assertEqual(len(table), 126)
        self.assertEqual(hashlib.sha256(table).hexdigest(),
                         "34808ab82b4cb4efa51e2cb79282b41d06354ea0a6ef5fedf0a94790cdf0fb96")
        self.assertEqual(hashlib.sha256(code).hexdigest(),
                         "317673a42d352986ed633a120afe8c1543835bc5522f19f5cde30741d1ef0bf5")

    @unittest.skipUnless(sys.platform == "darwin" and os.environ.get("NVMTL_TEST_BUNDLE"),
                         "set NVMTL_TEST_BUNDLE to the original signed Beta 11 bundle")
    def test_original_and_candidate(self):
        source = Path(os.environ["NVMTL_TEST_BUNDLE"])
        stage = self.work / "NVMTLDriver.bundle"
        candidate = gl.stage(source, stage)
        original = source / gl.PROGRAM
        gl.require_hash(original.read_bytes(), gl.ORIGINAL)
        self.assertEqual((source / gl.SEAL).read_bytes(), (stage / gl.SEAL).read_bytes())
        # Resolve the local symbols only in the two hash-checked, offline images.
        test = self.work / "compare"
        subprocess.run(["clang", "-arch", "x86_64", "-fobjc-arc", "-O2", "-framework", "Foundation",
                        Path(__file__).parent / "fixtures/nvmtl_air.m", "-o", test], check=True)
        for binary, fast in ((original, "0"), (candidate, "1")):
            with self.subTest(binary=binary):
                subprocess.run([test, binary, fast], check=True, timeout=60)
