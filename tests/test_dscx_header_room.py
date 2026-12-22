"""The Intel Metal drivers rebuilt from Tahoe's x86_64h cache fit their header even in the tightest shape (new selector
references and new strings both needed), the result is a well-formed signable image, ggmacho writes the same bytes as
rebuild.py, and commands that truly overrun the header room are still refused."""
import contextlib
import io
import os
import pathlib
import struct
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
sys.path.insert(0, os.path.join(ROOT, "mac", "tools", "dscx"))
import rebuild as R  # noqa: E402

CACHE = os.environ.get("NMX_TAHOE_X86_DSC", "")   # a Tahoe dyld_shared_cache_x86_64h, when this machine has one
DRV = "/System/Library/Extensions/AppleIntel%sGraphicsMTLDriver.bundle/Contents/MacOS/AppleIntel%sGraphicsMTLDriver"
LC_RPATH = 0x8000001C


def commands(path):
    b = pathlib.Path(path).read_bytes()
    n, size = struct.unpack_from("<II", b, 16)
    out, o = [], 32
    for _ in range(n):
        cmd, sz = struct.unpack_from("<II", b, o)
        out.append((cmd, b[o:o + sz])); o += sz
    return size, out


def segments(cmds):
    segs = []
    for cmd, raw in cmds:
        if cmd != 0x19: continue
        name = raw[8:24].rstrip(b"\0").decode()
        vm, vms, fo, fs, _, _, nsec, _ = struct.unpack_from("<QQQQIIII", raw, 24)
        secs = [(raw[72 + 80 * k:88 + 80 * k].rstrip(b"\0").decode(),) + struct.unpack_from("<QQI", raw, 72 + 80 * k + 32)
                for k in range(nsec)]
        segs.append(dict(name=name, vm=vm, vms=vms, fo=fo, fs=fs, secs=secs))
    return segs


def run(img, out, force=False, extra_cmd=None):
    """rebuild.py in this process; extra_cmd is appended to the cached image's own commands (kept verbatim)"""
    os.environ.pop("DSCX_FORCE_NEW_SELREFS", None)
    if force: os.environ["DSCX_FORCE_NEW_SELREFS"] = "1"
    orig = R.Cache.macho
    def macho(self, addr):
        mo = orig(self, addr)
        if extra_cmd and addr == self.images[self.image_index(img)][0]: mo = dict(mo, cmds=mo["cmds"] + [extra_cmd])
        return mo
    R.Cache.macho = macho
    try:
        with contextlib.redirect_stdout(io.StringIO()) as so:
            rc = R.rebuild(CACHE, img, out)
        return rc, so.getvalue()
    finally:
        R.Cache.macho = orig
        os.environ.pop("DSCX_FORCE_NEW_SELREFS", None)


def rpath(size):
    return (LC_RPATH, struct.pack("<III", LC_RPATH, size, 12) + b"@loader_path".ljust(size - 12, b"\0"))


@unittest.skipUnless(CACHE and os.path.isfile(CACHE), "set NMX_TAHOE_X86_DSC to a Tahoe dyld_shared_cache_x86_64h to run")
class HeaderRoom(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.mkdtemp()
        cls.gg = os.path.join(cls.tmp, "ggmacho")
        r = subprocess.run(["/bin/bash", os.path.join(ROOT, "native", "ggmacho", "build.sh"), cls.gg], capture_output=True, text=True)
        assert r.returncode == 0, r.stdout + r.stderr

    def out(self, name):
        return os.path.join(self.tmp, name)

    def test_both_drivers_fit_with_new_selector_refs_and_new_strings_and_are_well_formed(self):
        for chip in ("KBL", "ICL"):
            o = self.out(chip + ".force")
            rc, log = run(DRV % (chip, chip), o, force=True)
            self.assertEqual(rc, 0, log)
            self.assertIn(" new selector refs", log)
            self.assertNotIn(" 0 new selector refs", log)        # the tight shape really was taken
            size, cmds = commands(o)
            segs = segments(cmds)
            room = min(s[1] for s in segs[0]["secs"]) - segs[0]["vm"] - 32
            self.assertLessEqual(size + 16, room, f"{chip}: {size} + 16 > {room}")
            names = [x[0] for s in segs for x in s["secs"]]
            self.assertIn("__objc_selrefs", [x[0] for x in segs[-2]["secs"]])   # the new refs, in the last data segment
            self.assertNotIn("__dscx_methname", names)
            self.assertNotIn("__DSCX_GOT", [s["name"] for s in segs])         # the shared GOT rides the image-info segment
            ii = next(s for s in segs if any(x[0] == "__objc_imageinfo" for x in s["secs"]))
            self.assertEqual(ii["fo"], ii["vm"] - segs[0]["vm"])              # dyld reads it from the raw file
            for a, b in zip(segs, segs[1:]):
                self.assertLessEqual(a["vm"] + a["vms"], b["vm"], f"{chip}: {a['name']} overlaps {b['name']} in memory")
                self.assertLessEqual(a["fo"] + a["fs"], b["fo"], f"{chip}: {a['name']} overlaps {b['name']} in the file")
            r = subprocess.run(["otool", "-l", o], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual(r.stdout.count("\nLoad command "), len(cmds), "otool parses every command")
            for bad in ("truncated", "malformed", "extends past"):
                self.assertNotIn(bad, r.stdout + r.stderr)
            r = subprocess.run(["codesign", "-f", "-s", "-", o], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            r = subprocess.run(["codesign", "-v", o], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)

    def test_ggmacho_writes_the_same_bytes_as_rebuild_py(self):
        for chip, force in (("KBL", False), ("KBL", True), ("ICL", True)):
            img, a, b = DRV % (chip, chip), self.out(f"{chip}{force}.py"), self.out(f"{chip}{force}.gg")
            rc, log = run(img, a, force=force)
            self.assertEqual(rc, 0, log)
            env = dict(os.environ, DSCX_FORCE_NEW_SELREFS="1" if force else "")
            r = subprocess.run([self.gg, "rebuild", CACHE, img, b], capture_output=True, text=True, env=env)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertEqual(pathlib.Path(a).read_bytes(), pathlib.Path(b).read_bytes(), f"{chip} force={force}")

    def test_commands_that_fill_the_room_exactly_fit_and_eight_bytes_more_are_refused(self):
        img = DRV % ("KBL", "KBL")
        rc, log = run(img, self.out("edge.base"), force=True)
        self.assertEqual(rc, 0, log)
        size, cmds = commands(self.out("edge.base"))
        text = segments(cmds)[0]
        room = min(s[1] for s in text["secs"]) - text["vm"] - 32
        spare = room - 16 - size                          # 32 on the measured 25G241 cache
        self.assertGreaterEqual(spare, 16)
        rc, log = run(img, self.out("edge.fit"), force=True, extra_cmd=rpath(spare))
        self.assertEqual(rc, 0, log)
        self.assertEqual(commands(self.out("edge.fit"))[0] + 16, room)
        with self.assertRaises(R.Fail) as e:
            run(img, self.out("edge.over"), force=True, extra_cmd=rpath(spare + 8))
        self.assertEqual(str(e.exception), f"load commands need {room - 8} bytes + 16 for a code signature, header room is {room}")
        self.assertFalse(os.path.exists(self.out("edge.over")))


if __name__ == "__main__":
    unittest.main()
