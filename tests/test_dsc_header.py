import os
import struct
import sys
import tempfile
import unittest

sys.path[0:0] = [os.path.join(os.path.dirname(__file__), "..", "tools", g) for g in ("build", "check", "corpus")]
import dsc_header  # noqa: E402


def make_cache(path, uuid=b"\x11" * 16, images=("/System/A", "/System/B"), pad=b""):
    """A minimal dyld_cache_header: magic, one mapping, the new-style images table at 0x1C0, paths after it."""
    buf = bytearray(0x1000)
    buf[0:16] = b"dyld_v1  x86_64\0"
    struct.pack_into("<II", buf, 16, 0x200, 1)
    buf[88:104] = uuid
    struct.pack_into("<QQQII", buf, 0x200, 0x7FF800000000, 0x3000, 0, 5, 5)
    struct.pack_into("<II", buf, 0x1C0, 0x300, len(images))
    off = 0x400
    for i, name in enumerate(images):
        struct.pack_into("<QQQII", buf, 0x300 + 32 * i, 0x7FF800001000 + 0x1000 * i, 0, 0, off, 0)
        buf[off:off + len(name) + 1] = name.encode() + b"\0"
        off += len(name) + 1
    struct.pack_into("<QQ", buf, 40, 0x1000 + len(pad), 0x100)      # the code signature starts after the body
    with open(path, "wb") as fh:
        fh.write(bytes(buf) + pad)


class Describe(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()

    def p(self, n):
        return os.path.join(self.tmp, n)

    def test_reads_uuid_mappings_and_dylib_list(self):
        make_cache(self.p("a"))
        d = dsc_header.describe(self.p("a"))
        self.assertEqual(d["uuid"], "11" * 16)
        self.assertEqual(len(d["mappings"]), 1)
        self.assertEqual(sorted(d["images"]), ["/System/A", "/System/B"])

    def test_a_file_that_is_not_a_cache_is_refused_not_guessed(self):
        with open(self.p("x"), "wb") as fh:
            fh.write(b"MZ" + b"\0" * 600)
        with self.assertRaises(ValueError):
            dsc_header.describe(self.p("x"))
        self.assertEqual(dsc_header.main([self.p("x")]), 1)

    def test_identical_files_are_reported_identical(self):
        make_cache(self.p("a"))
        make_cache(self.p("b"))
        self.assertIn("byte-identical", dsc_header.compare(self.p("a"), self.p("b")))

    def test_a_different_build_shows_uuid_and_dylib_differences(self):
        make_cache(self.p("a"))
        make_cache(self.p("b"), uuid=b"\x22" * 16, images=("/System/A", "/System/C"))
        out = dsc_header.compare(self.p("a"), self.p("b"))
        self.assertIn("uuid DIFFERENT", out)
        self.assertIn("only in A: /System/B", out)
        self.assertIn("only in B: /System/C", out)

    def test_same_uuid_and_list_with_changed_bytes_counts_pages(self):
        make_cache(self.p("a"), pad=b"\0" * 8192)
        make_cache(self.p("b"), pad=b"\0" * 4096 + b"\1" + b"\0" * 4095)
        out = dsc_header.compare(self.p("a"), self.p("b"))
        self.assertIn("uuid equal", out)
        self.assertIn("1 of 3 4 KiB pages differ", out)


if __name__ == "__main__":
    unittest.main()
