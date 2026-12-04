"""p1401/kc_fileset.py reads a kernel collection (MH_FILESET) in pure Python. The fixture is a small collection built here
with the same structure a real one has: a fileset header, entries that carry their own chained-fixup table (kernel-cache
pointer format 11), a symbol table with undefined symbols, and a LC_DYSYMTAB. One arm reads a real Intel auxiliary collection
when this machine has one (skipped otherwise, and the skip says so)."""
import os
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from p1401 import kc_fileset as kc  # noqa: E402

CPU = 0x01000007
REAL_AUX = os.path.expanduser("~/Work/apple/beta4/rel-b4/kc/aux.kc")


def lc(cmd, body):
    body = body + b"\0" * ((-len(body)) % 8)
    return struct.pack("<II", cmd, 8 + len(body)) + body


def seg(name, vm, size, off, fsize):
    return lc(kc.LC_SEGMENT_64, struct.pack("<16s4Q2iII", name, vm, size, off, fsize, 7, 7, 0, 0))


def ptr(target, level, nxt):
    return struct.pack("<Q", target | (level << 30) | (nxt << 51))


def build(undefined=2, self_only=False, imports=0, extrel=0, filetype=kc.MH_FILESET, entry_id=b"com.test.RTC", boot=False):
    """A collection of 0x4000 bytes with one entry at 0x1000 (text), 0x2000 (data with a chain of 3 pointers), 0x3000 (linkedit)."""
    data = bytearray(0x6000)
    # entry header
    chain_off = 0x3200
    cmds = [seg(b"__TEXT", 0x1000, 0x1000, 0x1000, 0x1000), seg(b"__DATA", 0x2000, 0x1000, 0x2000, 0x1000),
            lc(kc.LC_SYMTAB, struct.pack("<4I", 0x3000, 1 + undefined, 0x3100, 0x40)),
            lc(kc.LC_DYSYMTAB, struct.pack("<18I", 0, 1, 1, 0, 1, undefined, 0, 0, 0, 0, 0, 0, 0, 0, 0, extrel, 0, 0)),
            lc(kc.LC_DYLD_CHAINED_FIXUPS, struct.pack("<II", chain_off, 0x100))]
    body = b"".join(cmds)
    data[0x1000:0x1000 + 32] = struct.pack("<8I", kc.MH_MAGIC_64, CPU, 3, kc.MH_KEXT_BUNDLE, len(cmds), len(body), 0, 0)
    data[0x1020:0x1020 + len(body)] = body
    # chained fixups: header, starts_in_image(2 segments, only the second has pages), starts_in_segment
    hdr = struct.pack("<7I", 0, 28, 28 + 20, 28 + 20, imports, 1, 0)
    starts_in_image = struct.pack("<III", 2, 0, 12)
    sis = struct.pack("<IHHQIH", 24, 0x1000, 11, 0x1000, 0, 1) + struct.pack("<H", 0)
    data[chain_off:chain_off + 28] = hdr
    data[chain_off + 28:chain_off + 28 + len(starts_in_image)] = starts_in_image
    data[chain_off + 28 + 12:chain_off + 28 + 12 + len(sis)] = sis
    # three chained pointers in __DATA: self (level 3), then two into other collections unless self_only
    if boot:
        # a BOOT collection: every pointer is cache level 0; one points at the entry itself, two at the kernel entry
        p = [ptr(0x1100, 0, 8), ptr(0x5100, 0, 8), ptr(0x5200, 0, 0)]
    else:
        p = [ptr(0x1100, 3, 8), ptr(0x1200 if self_only else 0x9000, 3 if self_only else 0, 8),
             ptr(0x1300 if self_only else 0xA000, 3 if self_only else 1, 0)]
    for i, q in enumerate(p):
        data[0x2000 + 8 * i:0x2000 + 8 * i + 8] = q
    # symbols: one defined, `undefined` undefined (type 0x01 external undefined; 0x0f defined external in section 1)
    syms = struct.pack("<IBBHQ", 1, 0x0F, 1, 0, 0x1100)
    for strx in (8, 16)[:undefined]:
        syms += struct.pack("<IBBHQ", strx, 0x01, 0, 0, 0)
    data[0x3000:0x3000 + len(syms)] = syms
    names = b"\0_start\0_IOFree\0_IODelay\0"
    data[0x3100:0x3100 + len(names)] = names
    # collection header
    entry_lc = struct.pack("<QQII", 0x1000, 0x1000, 32, 0) + entry_id + b"\0"
    entry_lc += b"\0" * ((-len(entry_lc)) % 8)
    top = [seg(b"__TEXT", 0x0, 0x1000, 0, 0x1000), lc(kc.LC_FILESET_ENTRY, entry_lc)]
    if boot:
        # the kernel is a fileset entry of its own, header at 0x4000, one segment at vm 0x5000
        kbody = seg(b"__TEXT", 0x5000, 0x1000, 0x5000, 0x1000)
        data[0x4000:0x4020] = struct.pack("<8I", kc.MH_MAGIC_64, CPU, 3, 2, 1, len(kbody), 0, 0)
        data[0x4020:0x4020 + len(kbody)] = kbody
        klc = struct.pack("<QQII", 0x4000, 0x4000, 32, 0) + b"com.apple.kernel\0"
        top.append(lc(kc.LC_FILESET_ENTRY, klc + b"\0" * ((-len(klc)) % 8)))
    tb = b"".join(top)
    data[0:32] = struct.pack("<8I", kc.MH_MAGIC_64, CPU, 3, filetype, len(top), len(tb), 0, 0)
    data[32:32 + len(tb)] = tb
    return bytes(data)


class Reader(unittest.TestCase):
    def test_the_entries_are_listed_and_the_header_is_checked(self):
        d = build()
        self.assertEqual([e["id"] for e in kc.fileset_entries(d, kc.parse_header(d))], ["com.test.RTC"])
        with self.assertRaises(kc.KCError):
            kc.analyze(build(filetype=kc.MH_KEXT_BUNDLE), "com.test.RTC")      # not a collection
        with self.assertRaises(kc.KCError):
            kc.analyze(build(), "com.apple.driver.AppleRTC")                   # no such entry
        with self.assertRaises(kc.KCError):
            kc.parse_header(b"\0" * 64)

    def test_a_truncated_file_stops_with_a_message_not_a_traceback(self):
        d = build()
        with self.assertRaises(kc.KCError):
            kc.analyze(d[:0x2008], "com.test.RTC")       # ends inside the entry's pointer chain / tables

    def test_the_planted_pointers_are_found_before_any_zero_is_believed(self):
        r = kc.analyze(build(), "com.test.RTC")
        self.assertEqual(r["entry_pointers"]["count"], 3)                       # positive control: the 3 planted pointers
        self.assertEqual(r["entry_pointers"]["by_cache_level"], {3: 1, 0: 1, 1: 1})
        self.assertEqual(r["entry_pointers"]["own_level"], 3)
        self.assertEqual(r["entry_pointers"]["self_references"], 1)
        self.assertEqual(r["collection_fixups"]["pointer_formats"], ["DYLD_CHAINED_PTR_X86_64_KERNEL_CACHE"])
        self.assertEqual(r["symtab"]["undefined"], 2)
        self.assertEqual(r["undefined_examples"], ["_IOFree", "_IODelay"])

    def test_outside_pointers_and_undefined_symbols_without_a_record_are_not_relinkable(self):
        why, v = kc.verdict(kc.analyze(build(), "com.test.RTC"))
        self.assertEqual(v, "not relinkable by a simple extraction")
        self.assertTrue(any("nothing records which symbol" in w for w in why))

    def test_a_self_contained_entry_is_relinkable(self):
        _why, v = kc.verdict(kc.analyze(build(undefined=0, self_only=True), "com.test.RTC"))
        self.assertEqual(v, "relinkable")

    def test_a_record_of_the_uses_makes_it_relinkable(self):
        self.assertEqual(kc.verdict(kc.analyze(build(extrel=5), "com.test.RTC"))[1], "relinkable")      # external relocations kept
        self.assertEqual(kc.verdict(kc.analyze(build(imports=4), "com.test.RTC"))[1], "relinkable")      # binds kept in the table

    def test_in_a_boot_collection_level_0_is_the_file_itself_and_pointers_are_placed_by_the_entry_that_holds_them(self):
        r = kc.analyze(build(boot=True), "com.test.RTC")
        ep = r["entry_pointers"]
        self.assertEqual((ep["count"], ep["own_level"]), (3, 0))
        self.assertEqual(ep["self_references"], 1)
        self.assertEqual(ep["other_entries"], {"com.apple.kernel": 2})
        self.assertEqual(ep["other_collections"], {})
        text = "\n".join(kc.verdict(r)[0])
        self.assertIn("1 point into the entry itself, 2 into other entries of this file (com.apple.kernel x2), 0 into other collections", text)
        self.assertNotIn("levels []", text)
        self.assertEqual(kc.verdict(r)[1], "not relinkable by a simple extraction")

    def test_in_an_aux_collection_other_levels_are_other_collections(self):
        ep = kc.analyze(build(), "com.test.RTC")["entry_pointers"]
        self.assertEqual((ep["own_level"], ep["self_references"], ep["other_entries"]), (3, 1, {}))
        self.assertEqual(ep["other_collections"], {0: 1, 1: 1})

    def test_the_report_says_it_is_not_a_kmutil_run(self):
        self.assertIn("UNVERIFIED: whether kmutil accepts", kc.render(kc.analyze(build(), "com.test.RTC")))

    def test_the_raw_slice_keeps_the_header_and_the_segment_bytes_and_is_marked_not_loadable(self):
        d = build()
        with tempfile.TemporaryDirectory() as out:
            path = kc.write_slice(d, "com.test.RTC", out)
            s = open(path, "rb").read()
            hdr = kc.parse_header(s)
            segs = kc.segments(s, hdr)
            self.assertEqual([x["name"] for x in segs], ["__TEXT", "__DATA"])
            data_seg = segs[1]
            self.assertEqual(s[data_seg["fileoff"]:data_seg["fileoff"] + 8], d[0x2000:0x2008])        # the first chained pointer
            self.assertEqual(s[:4], b"\xcf\xfa\xed\xfe")

    def test_the_command_line_lists_reports_and_stops_cleanly(self):
        import contextlib
        import io
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "x.kc")
            open(path, "wb").write(build())
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                self.assertEqual(kc.main([path]), 0)
                self.assertEqual(kc.main([path, "com.test.RTC", tmp]), 0)
            self.assertIn("com.test.RTC", out.getvalue())
            self.assertTrue(os.path.exists(os.path.join(tmp, "com.test.RTC.report.json")))
            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                self.assertEqual(kc.main([path, "com.apple.nope"]), 1)
            self.assertIn("STOP kc", err.getvalue())


class ChainStride(unittest.TestCase):
    """The "next" field counts 1 byte in the x86_64 kernel-cache format (11) and 4 bytes in format 8: a chain of adjacent words."""

    def walked(self, fmt, nxt):
        data = bytearray(0x2000)
        for i in range(3):
            data[0x1000 + 8 * i:0x1000 + 8 * i + 8] = ptr(0x100 * (i + 1), 0, nxt if i < 2 else 0)
        segs = [{"name": "__DATA", "fileoff": 0x1000, "filesize": 0x1000}]
        fix = {"segments": {0: {"pointer_format": fmt, "page_size": 0x1000, "page_starts": [0]}}}
        out, cut = kc.walk_fixups(bytes(data), segs, fix)
        return [off for off, _p in out], cut

    def test_format_11_steps_next_bytes_and_format_8_steps_four_times_next(self):
        self.assertEqual(self.walked(11, 8)[0], [0x1000, 0x1008, 0x1010])
        self.assertEqual(self.walked(8, 2)[0], [0x1000, 0x1008, 0x1010])

    def test_the_old_wrong_stride_would_have_skipped_words(self):
        offs = self.walked(11, 2)[0]                   # 2 bytes on in format 11: lands inside a word, not on the next one
        self.assertNotIn(0x1008, offs)


@unittest.skipUnless(os.path.exists(REAL_AUX), "SKIP: no real Intel auxiliary kernel collection on this machine")
class RealCollection(unittest.TestCase):
    def test_a_real_intel_collection_built_by_kmutil_reads_and_is_not_relinkable(self):
        d = open(REAL_AUX, "rb").read()
        top = kc.parse_header(d)
        self.assertEqual((top["cputype"], top["filetype"]), (CPU, kc.MH_FILESET))
        ids = [e["id"] for e in kc.fileset_entries(d, top)]
        self.assertIn("com.nullmoth.NMXAudio", ids)
        r = kc.analyze(d, "com.nullmoth.NMXAudio")
        self.assertEqual(r["collection_fixups"]["pointer_formats"], ["DYLD_CHAINED_PTR_X86_64_KERNEL_CACHE"])
        self.assertEqual(r["collection_fixups"]["imports_count"], 0)       # measured: the table records no binds
        self.assertEqual(r["dysymtab"]["external_relocs"], 0)              # measured: the relocations are gone
        self.assertGreater(r["symtab"]["undefined"], 100)
        self.assertEqual(kc.verdict(r)[1], "not relinkable by a simple extraction")


REAL_BOOT = os.environ.get("NMX_REAL_BKC", "")


@unittest.skipUnless(REAL_BOOT and os.path.exists(REAL_BOOT), "SKIP: set NMX_REAL_BKC to a real BootKernelExtensions.kc to run this arm")
class RealBootCollection(unittest.TestCase):
    def test_apples_boot_collection_places_every_pointer_of_apple_rtc_and_is_not_relinkable(self):
        r = kc.analyze(open(REAL_BOOT, "rb").read(), "com.apple.driver.AppleRTC")
        ep = r["entry_pointers"]
        self.assertEqual(ep["own_level"], 0)                       # in a boot collection level 0 is the file itself
        self.assertEqual(ep["count"], ep["self_references"] + sum(ep["other_entries"].values()) + sum(ep["other_collections"].values()) + ep["unplaced"])
        self.assertIn("com.apple.kernel", ep["other_entries"])
        self.assertEqual(kc.verdict(r)[1], "not relinkable by a simple extraction")


if __name__ == "__main__":
    unittest.main()
