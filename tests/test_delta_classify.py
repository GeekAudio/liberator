"""tools/build/delta_classify.py: literal bytes of a bsdiff patch are sorted into zero / Apple base / ours / unexplained.
Each class has a planted control that must land in it, and a negative control that must not."""
import bz2
import os
import random
import struct
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path[0:0] = [os.path.join(HERE, "tools", g) for g in ("build", "check", "corpus")]
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "tests"))
import delta_classify as dc  # noqa: E402


def off(v):
    return struct.pack("<Q", v if v >= 0 else (-v) | (1 << 63))


def make_patch(base, pieces):
    """pieces: list of ("copy", n) copying n base bytes unchanged, or ("lit", bytes). Returns the patch bytes."""
    ctrl, diff, extra, op = b"", b"", b"", 0
    pending = 0
    for kind, v in pieces + [("end", None)]:
        if kind == "copy":
            diff += b"\0" * v
            pending, op = pending + v, op + v
            continue
        lit = v if kind == "lit" else b""
        ctrl += off(pending) + off(len(lit)) + off(0)
        extra += lit
        pending = 0
    new = sum(v if k == "copy" else len(v) for k, v in pieces)
    c, d, e = bz2.compress(ctrl), bz2.compress(diff), bz2.compress(extra)
    return b"BSDIFF40" + struct.pack("<qqq", len(c), len(d), new) + c + d + e


class Classify(unittest.TestCase):
    def setUp(self):
        rnd = random.Random(7)
        self.tmp = tempfile.mkdtemp()
        self.base = bytes(rnd.getrandbits(8) for _ in range(20000))
        self.own = bytes(rnd.getrandbits(8) for _ in range(5000))
        self.novel = bytes(rnd.getrandbits(8) for _ in range(3000))
        self.lit_base = self.base[7001:7001 + 1000]       # Apple data at an odd alignment
        self.lit_own = self.own[100:100 + 800]
        self.zeros = b"\0" * 700
        pieces = [("copy", 100), ("lit", self.lit_base), ("copy", 50), ("lit", self.zeros), ("lit", self.lit_own),
                  ("lit", self.novel), ("copy", 10)]
        self.patch = os.path.join(self.tmp, "x.delta")
        with open(self.patch, "wb") as fh:
            fh.write(make_patch(self.base, pieces))
        self.basef = os.path.join(self.tmp, "base.bin")
        with open(self.basef, "wb") as fh:
            fh.write(self.base)
        self.ownf = os.path.join(self.tmp, "own.o")
        with open(self.ownf, "wb") as fh:
            fh.write(self.own)

    def counts(self, base=True, own=True):
        _t, c = dc.report(self.patch, self.basef if base else None, [self.ownf] if own else [])
        return c

    def test_each_planted_piece_lands_in_its_class(self):
        c = self.counts()
        self.assertEqual(c["zero"], 700)
        self.assertGreaterEqual(c["base"], 1000 - dc.WINDOW)      # a window at a time: at most one window of slack per run
        self.assertLessEqual(c["base"], 1000)
        self.assertGreaterEqual(c["own"], 800 - dc.WINDOW)
        self.assertLessEqual(c["own"], 800)
        self.assertGreaterEqual(c["unexplained"], 3000)           # the novel bytes are never called base or ours

    def test_without_the_base_or_own_files_the_same_bytes_are_unexplained_and_the_report_says_so(self):
        text, c = dc.report(self.patch, None, [])
        self.assertEqual(c["base"] + c["own"], 0)
        self.assertGreaterEqual(c["unexplained"], 1800)
        self.assertIn("NOT CHECKED: no --base", text)
        self.assertIn("NOT CHECKED: no --own", text)

    def test_the_patch_applied_to_its_base_rebuilds_the_planted_file(self):
        with open(self.patch, "rb") as fh:
            parsed = dc.parse(fh.read())
        out, _ = dc.apply_patch(self.base, parsed)
        self.assertEqual(out, self.base[:100] + self.lit_base + self.base[100:150] + self.zeros + self.lit_own
                         + self.novel + self.base[150:160])

    def test_apple_code_in_the_literals_is_reported(self):
        lit = b"\xcf\xfa\xed\xfe\x07\x00\x00\x01" + b"\x01" * 40
        p = os.path.join(self.tmp, "m.delta")
        with open(p, "wb") as fh:
            fh.write(make_patch(self.base, [("lit", lit)]))
        self.assertIn("Mach-O header", dc.report(p)[0])
        self.assertIn("none (no Mach-O", dc.report(self.patch)[0])

    def test_a_file_that_is_not_a_patch_is_refused(self):
        p = os.path.join(self.tmp, "n.delta")
        open(p, "wb").write(b"nope" * 20)
        self.assertEqual(dc.main([p]), 1)


class Manifest(unittest.TestCase):
    """--base-manifest/--root: the base is the slices a .src manifest names, cut from the user's own files."""

    def setUp(self):
        rnd = random.Random(11)
        self.tmp = tempfile.mkdtemp()
        self.root = os.path.join(self.tmp, "root")
        os.makedirs(os.path.join(self.root, "System", "Library", "Kernels"))
        os.makedirs(os.path.join(self.root, "System", "Library", "Extensions", "A B.kext"))
        self.f1 = bytes(rnd.getrandbits(8) for _ in range(9000))
        self.f2 = bytes(rnd.getrandbits(8) for _ in range(4000))
        self.p1 = os.path.join("System", "Library", "Kernels", "kernel")
        self.p2 = os.path.join("System", "Library", "Extensions", "A B.kext", "code")
        for rel, data in ((self.p1, self.f1), (self.p2, self.f2)):
            with open(os.path.join(self.root, rel), "wb") as fh:
                fh.write(data)
        self.rows = [(0, 5000, self.p1), (1000, 2000, self.p2)]
        self.base = self.f1[:5000] + self.f2[1000:3000]
        self.novel = bytes(rnd.getrandbits(8) for _ in range(1500))
        self.lit = self.f2[1500:1500 + 600]
        self.delta = os.path.join(self.tmp, "m.delta")
        with open(self.delta, "wb") as fh:
            fh.write(make_patch(self.base, [("copy", 300), ("lit", self.lit), ("lit", self.novel), ("copy", 100)]))

    def manifest(self, rows):
        path = os.path.join(self.tmp, "x.src")
        with open(path, "w") as fh:
            for off, size, rel in rows:
                fh.write(f"{off}\t{size}\t{rel}\n")
        return path

    def test_the_base_is_built_from_the_exact_slices_and_literals_from_it_are_apple_data(self):
        slices, problems = dc.build_base(self.rows, self.root)
        self.assertEqual((b"".join(slices), problems), (self.base, []))
        text, c = dc.report(self.delta, None, [], self.manifest(self.rows), self.root)
        self.assertIn("2 of 2 slices read", text)
        self.assertGreaterEqual(c["base"], 600 - dc.WINDOW)
        self.assertGreaterEqual(c["unexplained"], 1500)
        self.assertIn("applied to the manifest base", text)

    def test_a_missing_file_reports_UNKNOWN_and_its_bytes_are_not_called_ours_or_base(self):
        rows = self.rows + [(0, 100, "System/Library/Extensions/Gone.kext/Contents/MacOS/Gone")]
        text, c = dc.report(self.delta, None, [], self.manifest(rows), self.root)
        self.assertIn("UNKNOWN System/Library/Extensions/Gone.kext", text)
        self.assertIn("UNKNOWN base", text)
        self.assertNotIn("applied to the manifest base", text)
        self.assertEqual(c["own"], 0)
        # remove the file the literals came from: they must fall to unexplained, not base
        os.remove(os.path.join(self.root, self.p2))
        text, c = dc.report(self.delta, None, [], self.manifest(self.rows), self.root)
        self.assertEqual(c["base"], 0)
        self.assertIn("UNKNOWN " + self.p2, text)

    def test_a_short_file_and_a_bad_manifest_line_are_caught(self):
        with open(os.path.join(self.root, self.p2), "wb") as fh:
            fh.write(self.f2[:1500])
        _s, problems = dc.build_base(self.rows, self.root)
        self.assertEqual(len(problems), 1)
        self.assertIn("gives 500 bytes", problems[0])
        bad = os.path.join(self.tmp, "bad.src")
        with open(bad, "w") as fh:
            fh.write("12 only-two-fields\n")
        with self.assertRaises(ValueError):
            dc.read_manifest(bad)

    def test_the_command_line_needs_manifest_and_root_together(self):
        self.assertEqual(dc.main([self.delta, "--base-manifest", self.manifest(self.rows)]), 2)
        self.assertEqual(dc.main([self.delta, "--base-manifest", self.manifest(self.rows), "--root", self.root]), 0)

    def test_several_roots_first_hit_wins_and_each_root_is_counted(self):
        # root A (self.root) lacks p2; root B is a Kernel Debug Kit layout and holds both files, with a different kernel
        kdk = os.path.join(self.tmp, "kdk")
        for rel, data in ((self.p1, b"\x01" * 9000), (self.p2, self.f2)):
            full = os.path.join(kdk, "KDK.pkg", "Payload", rel)
            os.makedirs(os.path.dirname(full), exist_ok=True)
            with open(full, "wb") as fh:
                fh.write(data)
        os.remove(os.path.join(self.root, self.p2))
        used = {}
        slices, problems = dc.build_base(self.rows, [self.root, kdk], used)
        self.assertEqual(problems, [])
        self.assertEqual(slices[0], self.f1[:5000])                  # first root won for p1, not the kit's copy
        self.assertEqual(slices[1], self.f2[1000:3000])              # p2 came from the second root
        self.assertEqual(sorted(used.values()), [1, 1])
        self.assertIn(os.path.join(kdk, "KDK.pkg", "Payload"), used)  # a kit unpacked with --expand-full is found by itself
        text, _c = dc.report(self.delta, None, [], self.manifest(self.rows), [self.root, kdk])
        self.assertIn("2 of 2 slices read", text)
        self.assertIn("1 slice(s) from", text)

    def test_a_path_in_no_root_names_every_root_it_was_tried_in(self):
        other = os.path.join(self.tmp, "other")
        os.makedirs(other)
        _s, problems = dc.build_base([(0, 10, "System/nowhere")], [self.root, other])
        self.assertEqual(len(problems), 1)
        self.assertIn(self.root, problems[0])
        self.assertIn(other, problems[0])

    def test_the_command_line_takes_one_root_per_flag_more_than_once(self):
        argv = [self.delta, "--base-manifest", self.manifest(self.rows), "--root", self.root, "--root", self.tmp]
        self.assertEqual(dc.main(argv), 0)

    def test_the_real_beta7_manifest_parses(self):
        kit = os.environ.get("NULLMOTH_B7_KIT")
        if not kit:
            self.skipTest("NULLMOTH_B7_KIT not set: this arm did not run")
        rows = dc.read_manifest(os.path.join(kit, "laydown", "boot-26B123.src"))
        self.assertEqual(len(rows), 370)


def seg(name, fileoff, size, sects=()):
    body = struct.pack("<II16sQQQQiiII", 0x19, 72 + 80 * len(sects), name.encode(), 0, size, fileoff, size, 7, 7,
                       len(sects), 0)
    for sname, off, ssize in sects:
        body += struct.pack("<16s16sQQIIIIIIII", sname.encode(), name.encode(), 0, ssize, off, 0, 0, 0, 0, 0, 0, 0)
    return body


def macho(cmds):
    body = b"".join(cmds)
    return struct.pack("<IiiIIIII", 0xFEEDFACF, 0x01000007, 3, 0xC, len(cmds), len(body), 0, 0) + body


def fileset_made():
    """A small MH_FILESET: kernel-collection-like top header, one nested kext header, plist, symtab, strtab, fixups."""
    buf = bytearray(b"\x5a" * 0x4000)
    top = macho([
        seg("__TEXT_EXEC", 0x1000, 0x1000, [("__text", 0x1000, 0x800)]),
        seg("__PRELINK_INFO", 0x2000, 0x1000, [("__info", 0x2000, 0x400)]),
        seg("__LINKEDIT", 0x3000, 0x1000),
        struct.pack("<IIIIII", 0x2, 24, 0x3000, 4, 0x3100, 0x80),
        struct.pack("<IIII", 0x80000034, 16, 0x3200, 0x40),
        struct.pack("<IIQQII", 0x80000035, 48, 0, 0x1800, 32, 0) + b"com.x.kext\0".ljust(16, b"\0"),
    ])
    buf[0:len(top)] = top
    nested = macho([seg("__TEXT", 0x1800, 0x700, [("__text", 0x1A00, 0x100)]), seg("__DATA", 0x1C00, 0x100, [("__data", 0x1C00, 0x100)])])
    buf[0x1800:0x1800 + len(nested)] = nested
    return bytes(buf)


class Describe(unittest.TestCase):
    def setUp(self):
        self.made = fileset_made()
        self.tmp = tempfile.mkdtemp()
        self.patch = os.path.join(self.tmp, "k.delta")
        with open(self.patch, "wb") as fh:                      # the whole file is literal; the base is unrelated bytes
            fh.write(make_patch(b"\x00" * 64, [("lit", self.made)]))
        self.base = os.path.join(self.tmp, "base.bin")
        with open(self.base, "wb") as fh:
            fh.write(b"\x11" * 64)

    def kinds(self):
        text, c = dc.report(self.patch, self.base, [], describe_unexplained=True)
        mask = []
        with open(self.patch, "rb") as fh:
            parsed = dc.parse(fh.read())
        dc.classify(parsed[3], [b"\x11" * 64], [], mask)
        made, lits = dc.apply_patch(b"\x11" * 64, parsed)
        _t, kinds = dc.describe(made, dc.unexplained_runs(mask[0], lits))
        return text, kinds

    def test_each_structure_gets_its_own_class_and_the_counts_add_up(self):
        text, kinds = self.kinds()
        for k in ("mach-o header and load commands", "prelink info plist", "linkedit: symbol table", "linkedit: string table",
                  "linkedit: chained fixups", "kext/kernel code section", "kext/kernel data section",
                  "linkedit: other", "padding outside any segment"):
            self.assertIn(k, kinds, k)
        self.assertEqual(kinds["prelink info plist"], 0x400)
        self.assertEqual(kinds["linkedit: symbol table"], 64)
        self.assertEqual(kinds["linkedit: string table"], 0x80)
        self.assertEqual(kinds["linkedit: chained fixups"], 0x40)
        self.assertEqual(kinds["kext/kernel data section"], 0x100)
        with open(self.patch, "rb") as fh:
            extra = dc.parse(fh.read())[3]
        self.assertEqual(sum(kinds.values()), dc.classify(extra, [b"\x11" * 64], [])["unexplained"])   # every unexplained byte is placed
        self.assertIn("@0x2000+", text)                     # samples are printed with their offsets
        self.assertIn("com.x.kext: ", text)                 # the nested kext's own sections are named

    def test_a_run_in_a_gap_is_padding_and_not_called_code(self):
        _t, kinds = self.kinds()
        self.assertGreater(kinds["padding outside any segment"], 0)
        # 0x1000-0x1800 top __text (0x800) holds the nested header at 0x1800 only after it: nested code is 0x100 more
        self.assertEqual(kinds["kext/kernel code section"], 0x800 + 0x100)

    def test_a_file_that_is_not_a_macho_is_said_so_and_without_a_base_it_is_refused(self):
        text, kinds = dc.describe(b"\x00" * 100, [(0, 10)])
        self.assertEqual(kinds, {})
        self.assertIn("not a 64-bit Mach-O", text)
        text, _c = dc.report(self.patch, None, [], describe_unexplained=True)
        self.assertIn("DESCRIBE not possible", text)


class Relaxed(unittest.TestCase):
    """--relaxed: unexplained code/data bytes that are Apple's with relocations applied match the SAME kext's base bytes."""

    def setUp(self):
        import plistlib
        rnd = random.Random(5)
        self.tmp = tempfile.mkdtemp()
        body = [rnd.randrange(0x20, 0xE0) for _ in range(256)]
        for i in range(0, 200, 40):                              # a call with a 4-byte operand every 40 bytes
            body[i] = 0xE8
        self.code = bytes(body)
        words = []
        for i in range(32):                                       # even words are pointers, odd words are plain text-like data
            words.append(struct.pack("<Q", 0xFFFFFF8000000000 + rnd.randrange(1 << 30)) if i % 2 == 0
                         else bytes(rnd.randrange(0x20, 0xE0) for _ in range(8)))
        self.data = b"".join(words)
        self.kext = self.code + b"\x41" * 256 + self.data
        self.plist = plistlib.dumps({"CFBundleIdentifier": "com.x.kext"})
        made = bytearray(fileset_made())

        def moved_code(src):                                      # same code, other call targets
            out = bytearray(src)
            for i in range(0, 200, 40):
                out[i + 1:i + 5] = bytes(rnd.randrange(0x20, 0xE0) for _ in range(4))
            return bytes(out)
        made[0x1A00:0x1A80] = moved_code(self.code[:128])         # relocated Apple code
        novel = bytearray(rnd.randrange(0x20, 0xE0) for _ in range(128))   # novel bytes: the negative control
        for i in range(0, 120, 40):
            novel[i] = 0xE8
        self.novel = bytes(novel)
        made[0x1A80:0x1B00] = self.novel
        d = bytearray(self.data)
        for i in range(0, 256, 16):                               # every pointer word moved (and stored as a chain entry)
            d[i:i + 8] = struct.pack("<Q", 0x0008000000000000 + rnd.randrange(1 << 30))
        made[0x1C00:0x1D00] = bytes(d)
        self.made = bytes(made)
        root = os.path.join(self.tmp, "root", "System", "Library", "Extensions", "K.kext", "Contents")
        os.makedirs(os.path.join(root, "MacOS"))
        with open(os.path.join(root, "Info.plist"), "wb") as fh:
            fh.write(self.plist)
        with open(os.path.join(root, "MacOS", "K"), "wb") as fh:
            fh.write(self.kext)
        self.root = os.path.join(self.tmp, "root")
        self.rows = [(0, len(self.plist), "System/Library/Extensions/K.kext/Contents/Info.plist"),
                     (0, len(self.kext), "System/Library/Extensions/K.kext/Contents/MacOS/K")]
        self.src = os.path.join(self.tmp, "k.src")
        with open(self.src, "w") as fh:
            for off, size, rel in self.rows:
                fh.write(f"{off}\t{size}\t{rel}\n")
        self.delta = os.path.join(self.tmp, "r.delta")
        with open(self.delta, "wb") as fh:
            fh.write(make_patch(self.plist + self.kext, [("lit", self.made)]))

    def test_entry_slices_find_the_kext_by_bundle_id(self):
        slices, _p = dc.build_base(self.rows, self.root)
        ent = dc.entry_slices(self.rows, slices)
        self.assertEqual(ent["com.x.kext"], [(0, self.kext)])

    def test_relocated_code_and_data_match_the_same_kext_and_novel_bytes_do_not(self):
        text, _c = dc.report(self.delta, None, [], self.src, self.root, True, True)
        line = next(x for x in text.splitlines() if x.strip().startswith("kext/kernel code section:"))
        self.assertIn("match the same kext's base", line)
        code_total = int(line.split(":")[1].split(" bytes")[0])
        hit = int(line.split("; ")[1].split(" match")[0])
        self.assertGreaterEqual(hit, 128 - dc.RWIN)               # the relocated half is found
        self.assertLessEqual(hit, 128)                            # the novel half is not
        self.assertGreater(code_total, hit)
        dline = next(x for x in text.splitlines() if x.strip().startswith("kext/kernel data section:"))
        self.assertGreater(int(dline.split("; ")[1].split(" match")[0]), 0)

    def test_a_kernel_entry_without_a_base_slice_says_UNKNOWN_and_matches_nothing(self):
        text, _c = dc.report(self.delta, None, [], self.src, self.root, True, True)
        self.assertIn("no base slice for this entry: UNKNOWN", text)

    def test_own_objects_are_matched_the_same_way_and_relaxed_needs_a_manifest(self):
        own = os.path.join(self.tmp, "own.o")
        with open(own, "wb") as fh:
            own_code = bytearray(self.novel)                      # our code is the novel half, linked at other addresses
            for i in range(0, 120, 40):
                own_code[i + 1:i + 5] = b"\x77\x66\x55\x44"
            fh.write(bytes(own_code))
        text, _c = dc.report(self.delta, None, [own], self.src, self.root, True, True)
        line = next(x for x in text.splitlines() if x.strip().startswith("kext/kernel code section:"))
        self.assertGreaterEqual(int(line.split("; ")[2].split(" match")[0]), 128 - dc.RWIN)
        base = os.path.join(self.tmp, "b.bin")
        with open(base, "wb") as fh:
            fh.write(self.plist + self.kext)
        text, _c = dc.report(self.delta, base, [], None, None, True, True)
        self.assertIn("RELAXED not possible", text)


class Inspect(unittest.TestCase):
    def test_shapes_strings_and_magic_are_reported_for_a_matching_label(self):
        made = bytearray(fileset_made())
        text = b"<?xml version='1.0'?><plist><dict><key>Model</key></dict></plist>" + b"\x01" * 8
        made[0x1C00:0x1C00 + len(text)] = text
        out = dc.inspect_runs(bytes(made), [(0x1C00, 0x1D00)], "__DATA,__data")
        self.assertIn("com.x.kext: __DATA,__data @0x1c00+256", out)
        self.assertIn("magic [b'<?xml'", out)
        self.assertIn("<?xml version=", out.split("string:")[1])
        self.assertIn("entropy", out)
        self.assertIn("no unexplained run lands", dc.inspect_runs(bytes(made), [(0x1C00, 0x1D00)], "nothing"))

    def test_entropy_tells_random_from_a_table(self):
        rnd = random.Random(1)
        self.assertGreater(dc.entropy(bytes(rnd.getrandbits(8) for _ in range(4096))), 7.9)
        self.assertLess(dc.entropy(b"\x00\x01\x02\x03" * 1024), 2.1)

    def test_rip_relative_operands_are_masked_and_a_plain_byte_run_is_not(self):
        code = b"\x90" * 4 + b"\x48\x8d\x05" + b"\x11\x22\x33\x44" + b"\x90" * 4 + b"\xff\x15" + b"\x55\x66\x77\x88"
        other = code.replace(b"\x11\x22\x33\x44", b"\xaa\xbb\xcc\xdd").replace(b"\x55\x66\x77\x88", b"\x01\x02\x03\x04")
        self.assertEqual(dc.mask_code(code), dc.mask_code(other))
        self.assertNotEqual(code, other)
        plain, plain2 = b"\x90\x8d\x07" + b"\x11" * 9, b"\x90\x8d\x07" + b"\x22" * 9
        self.assertNotEqual(dc.mask_code(plain), dc.mask_code(plain2))     # a lea without the rip modrm stays compared


class ProveAndCompare(unittest.TestCase):
    def collection(self, words):
        import test_kc_fileset as tk
        data = bytearray(tk.build(boot=True))
        for i, w in enumerate(words):
            data[0x2000 + 8 * i:0x2000 + 8 * i + 8] = w
        return bytes(data)

    def test_words_that_are_chained_fixups_into_the_same_kext_are_proven(self):
        import test_kc_fileset as tk
        made = self.collection([tk.ptr(0x1100, 0, 8), tk.ptr(0x1200, 0, 8), tk.ptr(0x1300, 0, 0)])
        out = dc.prove_fixups(made, [(0x2000, 0x2018)], "__DATA")
        self.assertIn("3 word(s) sit at a location", out)
        self.assertIn("3 target the same kext's own segments", out)
        self.assertIn("verdict: relocated pointer tables (derived)", out)

    def test_level_zero_pointers_are_resolved_against_the_boot_collection(self):
        import test_kc_fileset as tk
        boot = tk.build(boot=True)                                 # entries: the kext (vm 0x1000..0x3000) and the kernel (0x5000..)
        sysk = bytearray(tk.build())                               # own level 3; its words are rewritten below

        def prove(words, level0=None):
            for i, w in enumerate(words):
                sysk[0x2000 + 8 * i:0x2000 + 8 * i + 8] = w
            return dc.prove_fixups(bytes(sysk), [(0x2000, 0x2018)], "__DATA", level0)
        words = [tk.ptr(0x1100, 3, 8), tk.ptr(0x5100, 0, 8), tk.ptr(0x1200, 3, 0)]
        self.assertIn("NOT proven", prove(words))                          # without the boot collection level 0 is unresolved
        out = prove(words, boot)
        self.assertIn("1 land in a boot entry, 0 in none", out)
        self.assertIn("com.apple.kernel: 1", out)
        self.assertIn("verdict: relocated pointer tables (derived)", out)
        out = prove([tk.ptr(0x1100, 3, 8), tk.ptr(0x9000, 0, 8), tk.ptr(0x1200, 3, 0)], boot)
        self.assertIn("0 land in a boot entry, 1 in none", out)             # a level-0 target that no boot entry holds
        self.assertIn("NOT proven", out)
        out = prove([tk.ptr(0x1100, 3, 8), tk.ptr(0x5100, 1, 8), tk.ptr(0x1200, 3, 0)], boot)
        self.assertIn("1 another cache level", out)                         # only level 0 is resolved, not level 1
        self.assertIn("NOT proven", out)

    def test_write_made_writes_the_patched_file_atomically(self):
        d = tempfile.mkdtemp()
        made = fileset_made()
        patch, base, dest = (os.path.join(d, n) for n in ("w.delta", "b.bin", "out.bin"))
        with open(patch, "wb") as fh:
            fh.write(make_patch(b"\x00" * 64, [("lit", made)]))
        with open(base, "wb") as fh:
            fh.write(b"\x00" * 64)
        text, _c = dc.report(patch, base, [], None, None, True, False, None, None, None, None, dest)
        self.assertIn("wrote the made file", text)
        with open(dest, "rb") as fh:
            self.assertEqual(fh.read(), made)
        self.assertFalse(os.path.exists(dest + ".part"))

    def test_a_top_level_table_without_starts_does_not_hide_the_entries_own_table(self):
        import test_kc_fileset as tk
        data = bytearray(tk.build(boot=True))
        data[0x4800:0x4800 + 32] = struct.pack("<7I", 0, 28, 28, 28, 0, 1, 0) + struct.pack("<I", 0)   # top table: 0 segments
        ncmds, sizeofcmds = struct.unpack_from("<II", data, 16)
        data[32 + sizeofcmds:32 + sizeofcmds + 16] = struct.pack("<IIII", 0x80000034, 16, 0x4800, 0x20)
        struct.pack_into("<II", data, 16, ncmds + 1, sizeofcmds + 16)
        out = dc.prove_fixups(bytes(data), [(0x2000, 0x2018)], "__DATA")
        self.assertIn("top-level yes, 0 segment(s) with starts; entry tables in 1 of 2 entries", out)
        self.assertIn("3 word(s) sit at a location", out)
        self.assertIn("verdict: relocated pointer tables (derived)", out)

    def test_a_pointer_into_another_entry_is_fine_but_a_target_in_no_entry_or_a_stray_word_is_not_proven(self):
        import test_kc_fileset as tk
        made = self.collection([tk.ptr(0x1100, 0, 8), tk.ptr(0x5100, 0, 8), tk.ptr(0x5200, 0, 0)])
        out = dc.prove_fixups(made, [(0x2000, 0x2018)], "__DATA")
        self.assertIn("1 target the same kext's own segments, 2 another entry", out)
        self.assertIn("com.apple.kernel: 2", out)
        self.assertIn("verdict: relocated pointer tables (derived)", out)          # a superclass in another kext is expected
        nowhere = self.collection([tk.ptr(0x1100, 0, 8), tk.ptr(0x7000, 0, 8), tk.ptr(0x5200, 0, 0)])
        out = dc.prove_fixups(nowhere, [(0x2000, 0x2018)], "__DATA")
        self.assertIn("1 no entry", out)
        self.assertIn("NOT proven", out)
        made = self.collection([tk.ptr(0x1100, 0, 8), tk.ptr(0x5100, 0, 8), tk.ptr(0x5200, 0, 0)])
        stray = bytearray(made)
        stray[0x2018:0x2020] = b"\x41" * 8                               # a non-zero word the chains do not list
        out = dc.prove_fixups(bytes(stray), [(0x2000, 0x2020)], "__DATA")
        self.assertIn("1 non-zero word(s) are NOT at a fixup location", out)
        self.assertIn("NOT a fixup: @0x2018", out)
        self.assertIn("decoded anyway as kernel-cache pointers: 1 word(s)", out)
        self.assertIn("NOT proven", out)

    def test_a_word_the_walk_did_not_reach_is_explained_by_its_page_state(self):
        kc = dc._kc()
        fix = {"segments": {0: {"page_size": 0x1000, "page_starts": [kc.START_NONE, 5, kc.START_MULTI | 0]}}}
        segs = [{"name": "__DATA", "fileoff": 0x2000, "filesize": 0x4000}, {"name": "__X", "fileoff": 0x6000, "filesize": 0x1000}]
        self.assertIn("page start NONE", dc._page_state(kc, fix, segs, 0x2100))
        self.assertIn("the page has a chain (start 5)", dc._page_state(kc, fix, segs, 0x3100))
        self.assertIn("beyond its 3 page starts", dc._page_state(kc, fix, segs, 0x5100))
        self.assertIn("segment __X has no fixup starts", dc._page_state(kc, fix, segs, 0x6100))
        self.assertIn("no top-level segment", dc._page_state(kc, fix, segs, 0x9000))

    def kext(self, text, size=0x100):
        buf = bytearray(0x400)
        head = macho([seg("__TEXT", 0, 0x400, [("__text", 0x100, size)])])
        buf[:len(head)] = head
        buf[0x100:0x100 + len(text)] = text
        path = os.path.join(tempfile.mkdtemp(), "K")
        with open(path, "wb") as fh:
            fh.write(bytes(buf))
        return path

    def made_with_text(self, text):
        made = bytearray(fileset_made())
        made[0x1A00:0x1A00 + len(text)] = text
        return bytes(made)

    def code(self, seed, call_operand):
        rnd = random.Random(seed)
        body = bytearray(rnd.randrange(0x20, 0xE0) for _ in range(0x100))
        for i in range(0, 200, 40):
            body[i] = 0xE8
            body[i + 1:i + 5] = call_operand
        return bytes(body)

    def test_the_same_code_relinked_compares_equal_and_another_build_shows_its_differences(self):
        a = self.code(3, b"\x01\x02\x03\x04")
        made = self.made_with_text(a)
        same = dc.compare_entry(made, "x.kext", self.kext(self.code(3, b"\x09\x09\x09\x09")))
        self.assertIn("256 of 256 compared bytes equal (100%)", same)
        self.assertNotIn("SIZES DIFFER", same)
        other = dc.compare_entry(made, "x.kext", self.kext(self.code(4, b"\x01\x02\x03\x04"), 0xF0))
        self.assertIn("SIZES DIFFER", other)
        self.assertIn("differs +0x", other)
        self.assertIn("do not occur in the kext section", other)

    def test_a_needle_that_matches_no_or_several_entries_is_refused(self):
        made = self.made_with_text(self.code(3, b"\0\0\0\0"))
        self.assertIn("0 entries match", dc.compare_entry(made, "nothing", self.kext(b"")))


if __name__ == "__main__":
    unittest.main()
