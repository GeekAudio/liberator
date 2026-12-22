"""DEP-D2: OcBinaryData is fetched at one recorded commit and every file is checked against its recorded sha256;
a branch URL is refused. Archives are built in memory, so nothing is fetched."""
import hashlib
import json
import os
import tempfile
from pathlib import Path
import unittest
import zipfile

from p1401 import ocbinarydata as oc

COMMIT = "a" * 40


def make_zip(path, files, top="OcBinaryData-" + COMMIT):
    with zipfile.ZipFile(path, "w") as z:
        z.writestr(top + "/", b"")
        for name, data in files.items():
            z.writestr(top + "/" + name, data)


def pin_for(files):
    return {"schema": 1, "commit": COMMIT, "files": {n: hashlib.sha256(d).hexdigest() for n, d in files.items()}}


class Pin(unittest.TestCase):
    FILES = {"Drivers/HfsPlus.efi": b"hfs", "Drivers/apfs_aligned.efi": b"apfs", "Resources/a.png": b"png"}

    def test_the_recorded_pin_is_valid_and_has_the_drivers(self):
        pin = oc.load_pin()
        self.assertRegex(pin["commit"], r"^[0-9a-f]{40}$")
        for name in ("Drivers/HfsPlus.efi", "Drivers/apfs_aligned.efi"):
            self.assertIn(name, pin["files"])
        oc.assert_pinned(oc.pinned_url(pin))

    def test_an_unpinned_url_is_refused(self):
        for bad in (oc.URL, "https://github.com/acidanthera/OcBinaryData/archive/master.zip",
                    "https://github.com/acidanthera/OcBinaryData/archive/640e7e9.zip",
                    "https://example.com/acidanthera/OcBinaryData/archive/" + COMMIT + ".zip"):
            with self.assertRaises(ValueError, msg=bad):
                oc.assert_pinned(bad)

    def test_a_pin_without_a_full_commit_or_a_real_sha_is_refused(self):
        for doc in ({"commit": "master", "files": {"a": "0" * 64}}, {"commit": COMMIT, "files": {}},
                    {"commit": COMMIT, "files": {"a": "abc"}}):
            with tempfile.TemporaryDirectory() as d:
                p = os.path.join(d, "pin.json")
                json.dump(doc, open(p, "w"))
                with self.assertRaises(ValueError):
                    oc.load_pin(p)

    def test_a_matching_archive_is_repacked_under_the_master_folder(self):
        with tempfile.TemporaryDirectory() as d:
            src, dst = os.path.join(d, "s.zip"), os.path.join(d, "d.zip")
            make_zip(src, self.FILES)
            oc.repack_verified(src, pin_for(self.FILES), dst)
            names = set(zipfile.ZipFile(dst).namelist())
            self.assertEqual(names, {"OcBinaryData-master/" + n for n in self.FILES})

    def test_one_changed_byte_extra_or_missing_file_is_refused(self):
        pin = pin_for(self.FILES)
        cases = {"changed": dict(self.FILES, **{"Drivers/HfsPlus.efi": b"hfX"}),
                 "extra": dict(self.FILES, **{"Drivers/evil.efi": b"x"}),
                 "missing": {k: v for k, v in self.FILES.items() if k != "Resources/a.png"}}
        for label, files in cases.items():
            with tempfile.TemporaryDirectory() as d:
                src, dst = os.path.join(d, "s.zip"), os.path.join(d, "d.zip")
                make_zip(src, files)
                with self.assertRaises(ValueError, msg=label):
                    oc.repack_verified(src, pin, dst)
                self.assertFalse(os.path.exists(dst), label + ": nothing is written on a mismatch")


if __name__ == "__main__":
    unittest.main()
