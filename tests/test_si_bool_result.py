"""S1: SIPersistentIDStoreCheckAccessAndScopesForOIDs / CheckSandboxForOIDs return a BOOL. x86-64 leaves the upper bits
of rax undefined; mds reads the whole w0 (status = w0 - 1) and sends it to its client, so a stale upper word made every
reply an error (PC capture: rax = 0x....01 with a random upper word on all calls). Both wrappers must keep only the
low byte, and the second one must exist and be routed.

Field evidence (PC, looping probe s1v13, 522 native returns): CheckSandboxForOIDs x520, every one with junk above the low
byte (al=1, maps fully approved); CheckAccessAndScopesForOIDs x2, rax=1 clean. So on the PC the empty results come from
CheckSandbox's status; the AccessAndScopes mask is belt-and-braces."""
import re, subprocess, pathlib, sys
R = pathlib.Path(__file__).resolve().parents[1]
def show(rev, path):
    return subprocess.run(["git", "-C", str(R), "show", f"{rev}:{path}"], capture_output=True, text=True).stdout
def body(src, name):
    m = re.search(r"void __arm2x86_abi_spi_%s\(void\) \{(.*?)\n\}" % name, src, re.S)
    return m.group(1) if m else None
def verdict(spi, xl):
    acc = body(spi, "SIPersistentIDStoreCheckAccessAndScopesForOIDs")
    sbx = body(spi, "SIPersistentIDStoreCheckSandboxForOIDs")
    return [
        ("AccessAndScopes keeps only the low byte of the result", bool(acc) and "(unsigned long)(unsigned char)f(" in acc),
        ("CheckSandboxForOIDs wrapper exists", sbx is not None),
        ("CheckSandboxForOIDs passes all seven arguments and keeps one byte",
         bool(sbx) and "(unsigned long)(unsigned char)f(A2X_RX(0), A2X_RX(1), A2X_RX(2), A2X_RX(3), A2X_RX(4), A2X_RX(5), A2X_RX(6))" in sbx),
        ("CheckSandboxForOIDs is routed in xlat2.py",
         "'_SIPersistentIDStoreCheckSandboxForOIDs': '__arm2x86_abi_spi_SIPersistentIDStoreCheckSandboxForOIDs'" in xl),
    ]
ok = True
for n, v in verdict((R / "source/interp/abi_spi.c").read_text(), (R / "source/translator/xlat2.py").read_text()):
    print(("ok   " if v else "FAIL ") + n); ok &= v
base = verdict(show("7709ce2", "source/interp/abi_spi.c"), show("7709ce2", "source/translator/xlat2.py"))
v = not any(x for _, x in base)
print(("ok   " if v else "FAIL ") + "NEG: the 7709ce2 sources fail all four checks"); ok &= v
import unittest
class Arms(unittest.TestCase):
    """The arms run (and print) at import; discovery loads this module like any other, so nothing may sys.exit here."""
    def test_every_arm_holds(self):
        self.assertTrue(ok, "an arm printed FAIL above")
if __name__ == "__main__":
    sys.exit(0 if ok else 1)
