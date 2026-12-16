"""Which cards and which macOS the NVRMLegacy bridge takes (kexts/NVRMLegacy/nvrml_policy.h), and that probe() asks
before it accepts.

Arms: Maxwell (GM107 0x1381, GM204 0x13c2) and Pascal (GP104 0x1b80, GP107 0x1c82, GP108 0x1d01) are taken; Kepler
(GK104 0x1180, GK208 0x128b), Volta (GV100 0x1d81), Turing (0x1e04, TU116 0x2184), Ampere (0x2204), Ada (0x2684),
Blackwell (0x2d05) and another vendor's card are not; the range edges 0x133f/0x1340 and 0x1d7f/0x1d80. Darwin 27 is taken,
26, 25 and 28 are not. Two mutants (the range widened to every NVIDIA id, the OS gate removed) must fail, so the arms are
shown to detect what they guard."""
import os, subprocess, tempfile, unittest

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
HDR = os.path.join(ROOT, "kexts/NVRMLegacy/nvrml_policy.h")
SRC = r'''
#include <stdio.h>
#include "nvrml_policy.h"
int main(void) {
  const unsigned ids[] = { 0x1381, 0x13c2, 0x1b80, 0x1c82, 0x1d01, 0x1180, 0x128b, 0x1d81, 0x1e04, 0x2184, 0x2204,
                           0x2684, 0x2d05, 0x133f, 0x1340, 0x1d7f, 0x1d80 };
  for (unsigned i = 0; i < sizeof ids / sizeof ids[0]; i++) printf("card %04x %d\n", ids[i], nvrml_card_supported(0x10de, ids[i]));
  printf("vendor 1002:1b80 %d\n", nvrml_card_supported(0x1002, 0x1b80));
  printf("darwin 25 %d 26 %d 27 %d 28 %d\n", nvrml_kernel_supported(25), nvrml_kernel_supported(26),
         nvrml_kernel_supported(27), nvrml_kernel_supported(28));
  return 0; }
'''
TAKEN = {0x1381, 0x13c2, 0x1b80, 0x1c82, 0x1d01, 0x1340, 0x1d7f}


def run(hdr_text):
    with tempfile.TemporaryDirectory() as t:
        with open(os.path.join(t, "nvrml_policy.h"), "w") as f:
            f.write(hdr_text)
        s, e = os.path.join(t, "g.c"), os.path.join(t, "g")
        with open(s, "w") as f:
            f.write(SRC)
        subprocess.run(["xcrun", "clang", "-w", "-I", t, "-o", e, s], check=True)
        return subprocess.run([e], capture_output=True, text=True, check=True).stdout


class NvrmlLoadGate(unittest.TestCase):
    def check(self, out):
        for line in out.splitlines():
            if line.startswith("card "):
                _, dev, got = line.split()
                self.assertEqual(int(got), 1 if int(dev, 16) in TAKEN else 0, line)
        self.assertIn("vendor 1002:1b80 0\n", out)
        self.assertIn("darwin 25 0 26 0 27 1 28 0\n", out)

    def header(self):
        with open(HDR) as f:
            return f.read()

    def test_gate(self):
        self.check(run(self.header()))

    def test_mutant_every_nvidia_card_fails(self):
        text = self.header()
        anchor = "return vendor == 0x10de && device >= 0x1340 && device < 0x1d80;"
        self.assertEqual(text.count(anchor), 1)
        with self.assertRaises(AssertionError):
            self.check(run(text.replace(anchor, "return vendor == 0x10de;")))

    def test_mutant_without_os_gate_fails(self):
        text = self.header()
        anchor = "return darwinMajor == 27;"
        self.assertEqual(text.count(anchor), 1)
        with self.assertRaises(AssertionError):
            self.check(run(text.replace(anchor, "return 1;")))

    def test_probe_asks_before_it_accepts(self):
        with open(os.path.join(ROOT, "kexts/NVRMLegacy/NVRMLegacy.cpp")) as f:
            src = f.read()
        p = src.index("IOService *NVRMLegacy::probe(IOService *provider, SInt32 *score)")
        body = src[p:src.index("\n}\n", p)]
        accept = body.index("return IOService::probe(provider, score);")
        for gate in ("nvrml_card_supported(vendor, device)", "nvrml_kernel_supported(version_major)", "nvrm_driver_off()"):
            self.assertLess(body.index(gate), accept, gate)


if __name__ == "__main__":
    unittest.main()
