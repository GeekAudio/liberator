"""retwidth2 (x86 return-width scanner) learns THUNK: a function that is only `jmp qword ptr [..]` has the width of
its target and is reported, not guessed. Planted functions give N8, N16, FULL and THUNK; the converter reads the real
`dyld_info -section_bytes` layout. NEG arm: the original scanner calls the thunk UNK, so the new verdict is real."""
import importlib.util, pathlib, subprocess, sys, tempfile
R = pathlib.Path(__file__).resolve().parents[1]
def load(path, name):
    spec = importlib.util.spec_from_file_location(name, path); m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m); return m
new = load(R / "tools/retwidth/retwidth2.py", "rw_new")
conv = load(R / "tools/retwidth/dyldinfo_to_fdump.py", "conv")
ok = True
def check(n, v):
    global ok; print(("ok   " if v else "FAIL ") + n); ok &= bool(v)
FUNCS = {
    "planted_bool":  bytes.fromhex("0f94c0c3"),               # sete al ; ret
    "planted_short": bytes.fromhex("6689f8c3"),               # mov ax, di ; ret
    "planted_full":  bytes.fromhex("4889f8c3"),               # mov rax, rdi ; ret
    "planted_thunk": bytes.fromhex("ff2512340000") + b"\xcc" * 4,   # jmp qword ptr [rip+0x3412]
}
funcs = [(n, 0x1000 + i * 0x40, b) for i, (n, b) in enumerate(FUNCS.items())]
try:
    res = dict(zip(FUNCS, [v for v, _ in new.run(funcs)]))
except Exception as e:
    res = {}; print("scanner could not run:", e)
check("bool-returning function is N8", res.get("planted_bool") == "N8")
check("16-bit return is N16", res.get("planted_short") == "N16")
check("full-width return is FULL", res.get("planted_full") == "FULL")
check("indirect-jump thunk is THUNK", res.get("planted_thunk") == "THUNK")
# NEG: the scanner before this change (the research copy, same code minus the thunk rule) cannot say THUNK
old_src = (R / "tools/retwidth/retwidth2.py").read_text().replace("elif t is None and ops.replace(' ', '').startswith('qwordptr['):", "elif False:")
d = pathlib.Path(tempfile.mkdtemp()); (d / "old.py").write_text(old_src)
old = load(d / "old.py", "rw_old")
oldres = dict(zip(FUNCS, [v for v, _ in old.run(funcs)]))
check("NEG: without the rule the same thunk is UNK", oldres.get("planted_thunk") == "UNK")
sample = """/System/Library/PrivateFrameworks/SpotlightIndex.framework/Versions/A/SpotlightIndex [x86_64h]:
(__TEXT,__text) section:
_planted_bool:
0x1A1385AF0: 0F 94 C0 C3 
_two_rows:
0x1A1385B00: 55 48 89 E5 48 89 F8 5D 55 48 89 E5 48 89 F8 5D 
0x1A1385B10: C3 
"""
rows = conv.convert(sample.splitlines())
check("converter reads labels and multi-row functions", rows == ["planted_bool EXEC 1a1385af0 0f94c0c3", "two_rows EXEC 1a1385b00 554889e54889f85d554889e54889f85dc3"])
check("converter strips ONE leading underscore (a __Name symbol keeps its own)", conv.convert(["__MDPlistX:", "0x10: C3 "]) == ["_MDPlistX EXEC 10 c3"])
# call passthrough, whole-body noreturn tail, indirect call, callee outside the dumps
P = [("callee_n8", 0x1000, bytes.fromhex("0f94c0c3")),
     ("caller", 0x1040, bytes.fromhex("e8bbffffff") + b"\xc3"),              # call callee_n8 ; ret
     ("noret_tail", 0x1080, bytes.fromhex("31c085ff7501c3e800000000")),        # xor eax,eax; test; jne L; ret; L: call (noreturn)
     ("icall", 0x10c0, bytes.fromhex("ffd0c3")),                               # call rax ; ret
     ("outcall", 0x1100, bytes.fromhex("e8") + (0x9000 - 0x1105).to_bytes(4, "little", signed=True) + b"\xc3"),
     ("cold_jcc", 0x1140, bytes.fromhex("85ff0f8500100000c3"))]               # test; jne <outside> ; ret  (rax = caller's)
new.WHOLE = True
r = dict(zip([x[0] for x in P], [v for v, _ in new.run(P)]))
check("direct call passthrough into a dumped N8 callee is N8", r["caller"] == "N8")
check("whole body ending in a noreturn call is FULL (not a fall-through)", r["noret_tail"] == "FULL")
check("indirect call result is UNK, reason ICALL", r["icall"] == "UNK" and "ICALL" in dict(zip([x[0] for x in P], [d for _, d in new.run(P)]))["icall"])
check("call to an address outside the dumps is UNK, reason OUTCALL", r["outcall"] == "UNK" and "OUTCALL" in dict(zip([x[0] for x in P], [d for _, d in new.run(P)]))["outcall"])
new.WHOLE = False
check("NEG: the same noreturn tail is UNK when the window may be cut", dict(zip([x[0] for x in P], [v for v, _ in new.run(P)]))["noret_tail"] == "UNK")
new.WHOLE = False
# stubs: bytes -> slot -> pointer value -> function start -> name; a call through a named stub takes the callee's declared width
sm = load(R / "tools/retwidth/stubmap.py", "sm")
three = "x:\n(__TEXT,__stubs) section:\n0x5000: FF 25 FA 0F 00 00 FF 25 F4 0F 00 00 FF 25 EE 0F 00 00 \n"
check("stub slots are stub address + 6 + disp32", [b for _, b in sm.stub_slots(three)] == [0x6000, 0x6000, 0x6000])
cl = pathlib.Path(tempfile.mkdtemp()); (cl / "data").mkdir(); (cl / "starts").mkdir()
one = "x:\n(__TEXT,__stubs) section:\n0x5000: FF 25 FA 0F 00 00 \n"
(cl / "starts" / "libfoo.txt").write_text("    -function_starts:\n        0x7000  _CFEqual\n")
def got(val):
    (cl / "data" / "libgot.txt").write_text("(__DATA_CONST,__got) section:\n0x6000: " + " ".join(f"{b:02X}" for b in val.to_bytes(8, "little")) + " \n")
got(0x7000)
names, why, img = sm.resolve(one, str(cl), "libfoo __TEXT 0x7000 4KB\n")
check("a stub's slot value, read from the dumped GOT, names the callee at that function start", names == {0x5000: "CFEqual"} and img == {0x5000: "libfoo"})
got(0x7008)
names, why, img = sm.resolve(one, str(cl), "libfoo __TEXT 0x7000 4KB\n")
check("NEG: a value inside a dumped image but not at a function start is NOT named", names == {} and "TARGET-NOT-A-START" in why[0x5000])
got(0x9000)
names, why, img = sm.resolve(one, str(cl), "libbar __TEXT 0x9000 4KB\n")
check("NEG: a value in an image whose starts were not dumped is unnamed and names the image to dump", names == {} and why[0x5000] == "TARGET-NOT-A-START in libbar")
(cl / "data" / "libgot.txt").write_text("(__DATA_CONST,__got) section:\n0x7000: 00 00 00 00 00 00 00 00 \n")
names, why, img = sm.resolve(one, str(cl), "")
gd = pathlib.Path(tempfile.mkdtemp()); (gd / "6000.bin").write_bytes((0x7000 | (0x1234 << 48)).to_bytes(8, "little") + b"\0" * 8)
(cl / "data" / "libgot2.txt").write_text("")
n2, w2, i2 = sm.resolve(one, str(cl), "", str(gd))
check("a slot copied out of the cache file (with slide-chain bits above the address) names the callee", n2 == {0x5000: "CFEqual"})
check("NEG: a slot no dumped section holds is SLOT-NOT-DUMPED, never read as zero", why[0x5000] == "SLOT-NOT-DUMPED")
# x86 cache data pointers: offset from the cache base with flag bit 41 set (measured on the 27.2 x86 cache)
c2 = pathlib.Path(tempfile.mkdtemp()); (c2 / "data").mkdir(); (c2 / "starts").mkdir()
(c2 / "starts" / "libfoo.txt").write_text("    -function_starts:\n        0x7ff800007000  _CFEqual\n")
segs2 = "libfoo __TEXT 0x7FF800007000 4KB\n"
def gblob(val):
    d = pathlib.Path(tempfile.mkdtemp()); (d / "6000.bin").write_bytes(val.to_bytes(8, "little") + b"\0" * 8); return str(d)
n3, w3, _ = sm.resolve(one, str(c2), segs2, gblob((1 << 41) | 0x7000))
check("a cache data pointer (base-relative, bit 41 set) names the callee", n3 == {0x5000: "CFEqual"})
n4, w4, _ = sm.resolve(one, str(c2), segs2, gblob((1 << 41) | 0x7008))
check("NEG: the same encoding that lands mid-function is NOT named", n4 == {} and "TARGET-NOT-A-START" in w4[0x5000])
try:
    sm.stub_addrs("x:\n(__TEXT,__stubs) section:\n0x5000: 90 90 90 90 90 90 \n"); refused = False
except SystemExit:
    refused = True
check("NEG: bytes that are not `jmp [rip+disp]` stubs are refused, not guessed", refused)
CALLER = [("stub_caller", 0x1200, bytes.fromhex("e8") + (0x5000 - 0x1205).to_bytes(4, "little", signed=True) + b"\xc3")]
new.WHOLE = True; new.EXTERN = {0x5000: "N8"}
check("call through a stub whose declared return is bool is N8", new.run(CALLER)[0][0] == "N8")
new.EXTERN = {}
check("NEG: the same call with the stub unnamed is UNK (OUTCALL)", new.run(CALLER)[0][0] == "UNK")
new.WHOLE = False
check("NEG: converter refuses an empty dump", subprocess.run([sys.executable, str(R / "tools/retwidth/dyldinfo_to_fdump.py"), "/dev/null"], capture_output=True).returncode != 0)
import unittest
from unittest import mock


class Toolchain(unittest.TestCase):
    def commands(self, *tools):
        # Test discovery independently of which LLVM tools this machine has installed.
        def find(name, path=None):
            if name in tools:
                return str(pathlib.Path(path or '/toolchain/bin') / name)
        with mock.patch.dict(new.os.environ, {}, clear=True), mock.patch.object(new.shutil, 'which', find):
            return new._commands()

    def test_standalone_assembler_has_priority(self):
        assembler, objdump = self.commands('llvm-objdump', 'llvm-mc', 'clang')
        self.assertEqual(pathlib.Path(objdump).name, 'llvm-objdump')
        self.assertEqual(pathlib.Path(assembler[0]).name, 'llvm-mc')
        self.assertIn('-triple=x86_64-apple-macos', assembler)

    def test_clang_still_targets_x86_macho_without_llvm_mc(self):
        assembler, _ = self.commands('llvm-objdump', 'clang')
        self.assertEqual(pathlib.Path(assembler[0]).name, 'clang')
        self.assertIn('x86_64-apple-macos', assembler)
        self.assertIn('-integrated-as', assembler)

    def test_missing_tools_are_reported(self):
        with self.assertRaisesRegex(FileNotFoundError, 'llvm-objdump'):
            self.commands('clang')
        with self.assertRaisesRegex(FileNotFoundError, 'llvm-mc or clang'):
            self.commands('llvm-objdump')

    def test_invalid_explicit_assembler_is_not_silently_replaced(self):
        with tempfile.TemporaryDirectory() as d, mock.patch.dict(new.os.environ, {'LLVM_MC': str(pathlib.Path(d) / 'missing')}):
            with self.assertRaisesRegex(FileNotFoundError, 'LLVM_MC'):
                new._commands()


class Arms(unittest.TestCase):
    """The arms run (and print) at import; discovery loads this module like any other, so nothing may sys.exit here."""
    def test_every_arm_holds(self):
        self.assertTrue(ok, "an arm printed FAIL above")
if __name__ == "__main__":
    sys.exit(0 if ok else 1)
