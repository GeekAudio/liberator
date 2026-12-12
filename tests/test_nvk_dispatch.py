"""Install the NVK dispatch change on temporary volumes, with a real Mach-O weak import."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import unittest

from tests import test_legacy_nvidia_27 as base

NVK = "Library/GPUBundles/nvmtl/libvulkan_nouveau.dylib"
METAL = "Library/GPUBundles/NVMTLDriver.bundle/Contents/MacOS/NVMTLDriver"
OFFSET = 17061944


@unittest.skipUnless(sys.platform == "darwin", "requires Mach-O and codesign")
class NvkDispatch(unittest.TestCase):
    def setUp(self):
        p = self.volume = base.Package()
        p.setUp()
        self.addCleanup(p.tearDown)
        self.input = p.pkg / "payload" / NVK
        self.output = p.data / NVK
        self.script = p.pkg / "install-driver.sh"
        # The unprivileged test owns its temporary volumes.
        self.script.write_text(self.script.read_text().replace('$a 0:0', f'$a {os.getuid()}:{os.getgid()}'))
        base.put(p.bin / "chown", b"#!/bin/bash\nexit 0\n")
        (p.bin / "chown").chmod(0o755)
        with (p.pkg / "auxkcload-job.sh").open("a") as aux:
            aux.write("\naux_place() { return 0; }\n")
        self.input.parent.mkdir(parents=True)
        plugin = p.pkg / "payload" / METAL
        plugin.parent.mkdir(parents=True)
        payload = os.environ.get("NVK_TEST_PAYLOAD")
        if payload:
            # Use the original verified Beta 11 payload without changing the pins.
            for f in (NVK, METAL):
                shutil.copyfile(Path(payload) / f, p.pkg / "payload" / f)
            self.offset = OFFSET
        else:
            subprocess.run(["cc", "-arch", "x86_64", "-dynamiclib", "-x", "c", "-",
                            "-Wl,-undefined,dynamic_lookup", "-Wl,-no_fixup_chains", "-o", self.input],
                           input=b"extern void nvk_Optional(void) __attribute__((weak_import));\n"
                                 b"void (*const optional)(void) = nvk_Optional;\n", check=True)
            plugin.write_bytes(b"test plugin")
            raw = self.input.read_bytes()
            self.offset = raw.index(b"\x3e\x41_nvk_Optional\0")
            local = raw[:self.offset] + b"\x30" + raw[self.offset + 1:]
            pins = {
                "908504968c9757d82340911ce5d63fda": base.md5(self.input),
                "2495059cf4f9bae5139e0706b1ee7fab": base.md5(plugin),
                "089b4a452f0849a5dedb200cc0105b4f1327acb5f678063cbb1746407fd83f14": hashlib.sha256(raw).hexdigest(),
                "87a4741e23a0fda3ad531a57650e5b5e3c15f1d733af24bce40a0ebed03f5381": hashlib.sha256(plugin.read_bytes()).hexdigest(),
                "fe6ed5a7f6320bcfdb9ad4e5dfe463ee6f5bfde17e717ed1d9098f00f9ee1a7b": hashlib.sha256(local).hexdigest(),
                f"seek={OFFSET}": f"seek={self.offset}",
            }
            text = self.script.read_text()
            for old, new in pins.items():
                self.assertIn(old, text)
                text = text.replace(old, new)
            self.script.write_text(text)
        with (p.pkg / "MANIFEST").open("a") as manifest:
            for f in (NVK, METAL):
                manifest.write(f"F 755 {base.md5(p.pkg / 'payload' / f)} /{f}\n")

    def install(self, mode, ids=("2206", "1AEF")):
        rc, log = self.volume.run_drv(mode, ids=ids)
        self.assertEqual(rc, 0, log)
        return log

    def test_dispatch_and_rollback(self):
        original = self.input.read_bytes()
        self.assertEqual(original[self.offset], 0x3e)
        self.assertNotIn("NVK: resolve", self.install("--dry-run", ("2206", "2D05")))
        self.assertIn("NVK: resolve", self.install("--dry-run"))
        self.assertFalse(self.output.exists())
        base.put(self.output, original)
        self.install("--apply")
        self.assertEqual(self.output.read_bytes()[self.offset], 0x30)
        self.assertEqual(self.input.read_bytes(), original)
        subprocess.run(["/usr/bin/codesign", "--verify", "--strict", self.output], check=True)
        self.assertIn(", 0 placed", self.install("--apply"))
        self.install("--uninstall")
        self.assertEqual(self.output.read_bytes(), original)

    def test_same_manifest_with_unrecognised_input_hash(self):
        # Even a matching manifest and PCI ID must not select a different binary layout.
        original = self.script.read_text()
        for f in (NVK, METAL):
            with self.subTest(path=f):
                digest = hashlib.sha256((self.volume.pkg / "payload" / f).read_bytes()).hexdigest()
                self.assertIn(digest, original)
                self.script.write_text(original.replace(digest, "0" * 64))
                self.assertNotIn("NVK: resolve", self.install("--dry-run"))
        self.assertFalse(self.output.exists())

    def test_uniforms_require_explicit_input_and_exact_stack(self):
        p = self.volume
        for ids, message in [(("2206", "2D05"), "requires the matching"),
                             (("2206",), "could not verify the staged")]:
            with self.subTest(ids=ids):
                rc, log = p.run_drv("--apply", "--nvmtl-air", str(p.pkg / "missing.bundle"), ids=ids)
                self.assertNotEqual(rc, 0, log)
                self.assertIn(message, log)
                self.assertFalse(self.output.exists())

    @unittest.skipUnless(os.environ.get("NVK_TEST_PAYLOAD") and os.environ.get("NVMTL_TEST_BUNDLE"),
                         "requires the Beta 11 payload and complete original bundle")
    def test_signed_uniforms_and_rollback(self):
        from tools.build import nvmtl_air as gl

        p = self.volume
        source = Path(os.environ["NVMTL_TEST_BUNDLE"])
        staged = p.pkg / "NVMTLDriver.bundle"
        candidate = gl.stage(source, staged)
        target = p.data / METAL
        stock = (p.pkg / "payload" / METAL).read_bytes()
        base.put(target, stock)
        # The minimal dispatch fixture ordinarily contains just the executable.
        root = (p.pkg / "payload" / METAL).parents[2]
        with (p.pkg / "MANIFEST").open("a") as manifest:
            for part in (gl.SEAL, Path("Contents/Info.plist")):
                entry = root / part
                base.put(entry, (source / part).read_bytes())
                path = entry.relative_to(p.pkg / "payload")
                manifest.write(f"F 644 {base.md5(entry)} /{path}\n")

        def install(mode):
            rc, log = p.run_drv(mode, "--nvmtl-air", str(staged), ids=("2206",))
            self.assertEqual(rc, 0, log)
            return log

        self.assertNotIn("NVMTL: defer", self.install("--dry-run"))
        self.assertIn("NVMTL: defer", install("--dry-run"))
        self.assertEqual(target.read_bytes(), stock)
        install("--apply")
        self.assertEqual(target.read_bytes(), candidate.read_bytes())
        self.assertEqual((p.pkg / "payload" / METAL).read_bytes(), stock)
        self.assertIn(", 0 placed", install("--apply"))
        self.install("--uninstall")
        self.assertEqual(target.read_bytes(), stock)
        candidate.write_bytes(stock)
        rc, log = p.run_drv("--apply", "--nvmtl-air", str(staged), ids=("2206",))
        self.assertNotEqual(rc, 0)
        self.assertIn("could not verify the staged", log)
        self.assertEqual(target.read_bytes(), stock)

    def test_wrong_output_is_rejected_before_install(self):
        seek = f"seek={self.offset}"
        self.script.write_text(self.script.read_text().replace(seek, "seek=1"))
        rc, log = self.volume.run_drv("--apply", ids=("2206",))
        self.assertNotEqual(rc, 0)
        self.assertIn("could not prepare the NVK dispatch tables", log)
        self.assertFalse(self.output.exists())
