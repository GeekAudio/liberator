"""The untyped door zero-extends al for the private natives named in the 8-bit-return tables. The two Spotlight
permission calls are indirect-jump thunks the static scan cannot classify, so they live in narrow8_extra.h; the lookup
searches both tables (binary search: each table must be sorted in strcmp order)."""
import re, subprocess, pathlib, sys
R = pathlib.Path(__file__).resolve().parents[1]
def show(rev, path):
    return subprocess.run(["git", "-C", str(R), "show", f"{rev}:{path}"], capture_output=True, text=True).stdout
def rows(src):
    return re.findall(r'^\s*"([^"]+)",', src, re.M)
want = ["SIPersistentIDStoreCheckAccessAndScopesForOIDs", "SIPersistentIDStoreCheckSandboxForOIDs"]
ok = True
def check(name, v):
    global ok; print(("ok   " if v else "FAIL ") + name); ok &= bool(v)
gen = rows((R / "source/interp/narrow8.h").read_text())
extra_p = R / "source/interp/narrow8_extra.h"
extra = rows(extra_p.read_text()) if extra_p.exists() else []
vara = (R / "source/interp/vararg.c").read_text()
def bytesorted(l): return all(a.encode() < b.encode() for a, b in zip(l, l[1:]))
check("generated table is sorted (binary search)", bytesorted(gen))
check("hand table is sorted (binary search)", bool(extra) and bytesorted(extra))
check("hand table holds both Spotlight permission calls", all(n in extra for n in want))
check("the two tables do not overlap", not set(gen) & set(extra))
check("vararg.c searches both tables through one helper", "narrow8_has(n)" in vara and vara.count("NARROW8[mid]") == 0 and "NARROW8_EXTRA" in vara)
check("both consumers use the helper (door flags and return mask)",
      "if (narrow8_has(n)) f |= 8;" in vara and "return narrow8_has(n);" in vara)
check("the generated table's declared size matches its rows", re.search(r"NARROW8\[(\d+)\]", (R / "source/interp/narrow8.h").read_text()).group(1) == str(len(gen)))
old_v = show("7709ce2", "source/interp/vararg.c")
old_gen = rows(show("7709ce2", "source/interp/narrow8.h"))
check("NEG: 7709ce2 has neither the helper nor the rows", "narrow8_has" not in old_v and not any(n in old_gen for n in want))
import unittest
class Arms(unittest.TestCase):
    """The arms run (and print) at import; discovery loads this module like any other, so nothing may sys.exit here."""
    def test_every_arm_holds(self):
        self.assertTrue(ok, "an arm printed FAIL above")
if __name__ == "__main__":
    sys.exit(0 if ok else 1)
