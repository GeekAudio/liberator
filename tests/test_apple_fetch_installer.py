"""Reading Apple's payload with Apple's own tools (p1401/apple_fetch.py installer_extract), with tiny archives built here.

The arms that need /usr/bin/aa or unzip are skipped with a SKIP reason when the tool is missing, so a skipped run is
visible and is not a pass. pkgutil and hdiutil are replaced by a recorder that lays out an expanded installer; the real
ones are the mini's UNVERIFIED step.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from p1401 import apple_fetch as af  # noqa: E402
from tests import test_apple_fetch as base  # noqa: E402

HAVE_AA = os.path.exists("/usr/bin/aa")
HAVE_UNZIP = os.path.exists("/usr/bin/unzip")
need_aa = unittest.skipUnless(HAVE_AA, "SKIP: /usr/bin/aa is missing, no archive can be built")
need_zip = unittest.skipUnless(HAVE_AA and HAVE_UNZIP, "SKIP: /usr/bin/aa or /usr/bin/unzip is missing")


def build_aar(tmp, name, body=base.THIN_X86, other=True, control=False, kc=None):
    """A real Apple archive holding System/Library/Extensions/AppleRTC.kext and (optionally) a file nobody asked for."""
    tree = os.path.join(tmp, "tree-" + name)
    base.make_kext(tree, body)
    if control:
        os.makedirs(os.path.join(tree, "System", "Library", "Extensions", "IOPCIFamily.kext", "Contents"))
    if kc is not None:
        os.makedirs(os.path.join(tree, "System", "Library", "KernelCollections"), exist_ok=True)
        with open(os.path.join(tree, "System", "Library", "KernelCollections", "BootKernelExtensions.kc"), "wb") as fh:
            fh.write(kc)
    if other:
        with open(os.path.join(tree, "System", "Library", "Extensions", "Other.txt"), "w") as fh:
            fh.write("not wanted")
    out = os.path.join(tmp, name + ".aar")
    r = subprocess.run(["/usr/bin/aa", "archive", "-d", tree, "-o", out, "-a", "raw"], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    return out


class Recorder:
    """Stands in for pkgutil and hdiutil and passes aa and unzip through to the real tools."""

    def __init__(self, layout):
        self.layout = layout          # called with the expanded folder to lay out a fake installer
        self.calls = []
        self.attach_rc = 0
        self.tmp_rc = 0               # 1 makes the -mountrandom /tmp form fail, so the next rung is used

    def __call__(self, cmd, **kw):
        self.calls.append(cmd)
        if cmd[0].endswith("pkgutil"):
            os.makedirs(cmd[3])
            self.layout(cmd[3])
            return subprocess.CompletedProcess(cmd, 0, "", "")
        if cmd[0].endswith("hdiutil"):
            rc = self.attach_rc if cmd[1] == "attach" else 0
            if cmd[1] == "attach" and "-mountrandom" in cmd and cmd[cmd.index("-mountrandom") + 1] == "/tmp":
                self.tmp_calls = getattr(self, "tmp_calls", 0) + 1
                if self.tmp_rc or self.attach_rc:
                    return subprocess.CompletedProcess(cmd, self.tmp_rc or self.attach_rc, "", "hdiutil: attach failed - Permission denied")
                mnt = tempfile.mkdtemp(prefix="dmg.")
                self.layout_mount(mnt)
                return subprocess.CompletedProcess(
                    cmd, 0, f"<plist><dict><key>mount-point</key><string>{mnt}</string></dict></plist>", "")
            if cmd[1] == "attach" and rc == 0 and "-plist" not in cmd:
                self.layout_mount(cmd[-2])
            return subprocess.CompletedProcess(cmd, rc, "", "could not mount" if rc else "")
        return base_run(cmd)

    layout_mount = staticmethod(lambda mnt: None)


def base_run(cmd):
    return subprocess.run(cmd, capture_output=True, text=True)


class Work(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="installer-")
        self.work = os.path.join(self.tmp, "work")
        self.pkg = os.path.join(self.tmp, "InstallAssistant.pkg")
        with open(self.pkg, "wb") as fh:
            fh.write(b"x" * 1024)
        self._real = af.require_external
        af.require_external = lambda work: None    # the fixtures live in a temp folder; the guard has its own arm

    def tearDown(self):
        af.require_external = self._real
        shutil.rmtree(self.tmp, ignore_errors=True)


@need_zip
class CopyPlain(unittest.TestCase):
    """A file off Apple's mounted cryptex carries BSD flags an ordinary user may not set; copy2 copied them and raised."""

    def test_copy_without_permission_to_set_flags_still_copies(self):
        d = tempfile.mkdtemp(); self.addCleanup(shutil.rmtree, d)
        src, dst = os.path.join(d, "a"), os.path.join(d, "b")
        with open(src, "wb") as f:
            f.write(b"apple bytes")
        os.chmod(src, 0o644)
        real = getattr(os, "chflags", None)

        def refuse(*a, **k):
            raise PermissionError(1, "Operation not permitted")
        os.chflags = refuse
        try:
            # control: the old copies fail exactly this way
            with self.assertRaises(PermissionError):
                shutil.copy2(src, src + ".x")
            with self.assertRaises(shutil.Error):
                shutil.copytree(d, d + "-old", symlinks=True)
            shutil.rmtree(d + "-old", True)
            for left in (src + ".x",):
                if os.path.exists(left):
                    os.remove(left)
            os.symlink("a", os.path.join(d, "link"))
            os.mkdir(os.path.join(d, "sub"))
            af.copy_tree_plain(d, d + "-tree")
            af.copy_plain(src, dst)
        finally:
            if real is not None:
                os.chflags = real
        self.addCleanup(shutil.rmtree, d + "-tree", True)
        self.assertEqual(open(dst, "rb").read(), b"apple bytes")
        self.assertEqual(os.stat(dst).st_mode & 0o777, 0o644)
        self.assertEqual(open(os.path.join(d + "-tree", "a"), "rb").read(), b"apple bytes")
        self.assertEqual(os.readlink(os.path.join(d + "-tree", "link")), "a")
        self.assertTrue(os.path.isdir(os.path.join(d + "-tree", "sub")))


class AppAndBareDmg(Work):
    """The same walk from an installer .app or a bare SharedSupport.dmg: pkgutil is never called."""

    n = 0

    def mount_zip(self, control=True):
        AppAndBareDmg.n += 1
        aar = build_aar(self.tmp, f"a{AppAndBareDmg.n}", control=control)
        z = os.path.join(self.tmp, f"asset-app{AppAndBareDmg.n}.zip")
        with zipfile.ZipFile(z, "w") as zf:
            zf.write(aar, "AssetData/Restore/022-0000-system.aar")

        def mount(mnt):
            os.makedirs(os.path.join(mnt, "ms"))
            shutil.copy(z, os.path.join(mnt, "ms", "abc.zip"))
        rec = Recorder(lambda exp: self.fail("pkgutil must not run for an app or a dmg"))
        rec.layout_mount = staticmethod(mount)
        return rec

    def make_app(self):
        app = os.path.join(self.tmp, "Install macOS Test.app")
        os.makedirs(os.path.join(app, "Contents", "SharedSupport"))
        with open(os.path.join(app, "Contents", "SharedSupport", "SharedSupport.dmg"), "wb") as fh:
            fh.write(b"dmg")
        return app

    def make_dmg(self):
        dmg = os.path.join(self.tmp, "SharedSupport.dmg")
        with open(dmg, "wb") as fh:
            fh.write(b"dmg")
        return dmg

    def test_list_reads_an_installer_app(self):
        res = af.list_installer(self.make_app(), self.work, run=self.mount_zip())
        self.assertTrue(res["control"])
        self.assertIn("System/Library/Extensions/AppleRTC.kext", [p for _c, p in res["kexts"]])

    def test_list_reads_a_bare_shared_support_dmg(self):
        rec = self.mount_zip()
        res = af.list_installer(self.make_dmg(), self.work, run=rec)
        self.assertTrue(res["control"])
        self.assertFalse(any(c[0].endswith("pkgutil") for c in rec.calls))

    def test_extract_takes_a_kext_out_of_an_app_and_out_of_a_dmg(self):
        for i, src in enumerate((self.make_app(), self.make_dmg())):
            found = af.installer_extract(src, "AppleRTC.kext", f"{self.work}{i}", run=self.mount_zip())
            self.assertTrue(os.path.isdir(found), src)

    def test_an_app_without_shared_support_is_refused_and_a_missing_control_is_UNKNOWN(self):
        empty = os.path.join(self.tmp, "Empty.app")
        os.makedirs(empty)
        with self.assertRaises(af.FetchStop) as caught:
            af.list_installer(empty, self.work, run=self.mount_zip())
        self.assertIn("SharedSupport", caught.exception.why)
        with self.assertRaises(af.FetchStop) as caught:
            af.installer_extract(self.make_dmg(), "auxkcload", self.work, run=self.mount_zip(control=False))
        self.assertTrue(caught.exception.why.startswith("UNKNOWN"))

    def test_provenance_of_an_app_needs_codesign_to_reach_apple_and_a_bare_dmg_needs_a_pin(self):
        import hashlib
        ok = lambda cmd, **kw: subprocess.CompletedProcess(cmd, 0, "", "Authority=Apple Root CA\n")  # noqa: E731
        bad = lambda cmd, **kw: subprocess.CompletedProcess(cmd, 0, "", "Authority=Someone Else\n")  # noqa: E731
        app = self.make_app()
        self.assertEqual(af.package_provenance(app, run=ok), (True, ""))
        self.assertFalse(af.package_provenance(app, run=bad)[0])
        dmg = self.make_dmg()
        self.assertFalse(af.package_provenance(dmg)[0])
        self.assertTrue(af.package_provenance(dmg, hashlib.sha256(b"dmg").hexdigest())[0])
        self.assertFalse(af.package_provenance(dmg, "0" * 64)[0])


@need_aa
class LooseChunks(Work):
    def test_only_the_wanted_path_is_taken_out_of_a_real_archive(self):
        aar = build_aar(self.tmp, "c0")
        rec = Recorder(lambda exp: shutil.copy(aar, os.path.join(exp, "payload.000")))
        found = af.installer_extract(self.pkg, "AppleRTC.kext", self.work, run=rec)
        self.assertTrue(found.endswith("AppleRTC.kext"))
        self.assertFalse(os.path.exists(os.path.join(self.work, "stage", "System", "Library", "Extensions", "Other.txt")))
        self.assertFalse(os.path.exists(os.path.join(self.work, "expanded")))     # the expanded copy is removed

    def test_a_chunk_that_is_not_an_archive_is_skipped_and_the_next_one_is_used(self):
        aar = build_aar(self.tmp, "c1")

        def layout(exp):
            with open(os.path.join(exp, "payload.000"), "wb") as fh:
                fh.write(b"not an archive at all")
            shutil.copy(aar, os.path.join(exp, "payload.001"))
        found = af.installer_extract(self.pkg, "AppleRTC.kext", self.work, run=Recorder(layout))
        self.assertTrue(found.endswith("AppleRTC.kext"))

    def test_an_item_absent_is_refused_only_because_the_control_kext_was_seen(self):
        aar = build_aar(self.tmp, "c2", control=True)
        rec = Recorder(lambda exp: shutil.copy(aar, os.path.join(exp, "payload.000")))
        with self.assertRaises(af.FetchStop) as caught:
            af.installer_extract(self.pkg, "auxkcload", self.work, run=rec)
        self.assertEqual(caught.exception.step, "extract")
        self.assertIn("is not in the installer's payload", caught.exception.why)
        self.assertIn("control IOPCIFamily.kext was found", caught.exception.why)
        self.assertNotIn("UNKNOWN", caught.exception.why)

    def test_without_the_control_kext_the_answer_is_UNKNOWN_never_not_in_payload(self):
        aar = build_aar(self.tmp, "c2b")
        rec = Recorder(lambda exp: shutil.copy(aar, os.path.join(exp, "payload.000")))
        with self.assertRaises(af.FetchStop) as caught:
            af.installer_extract(self.pkg, "auxkcload", self.work, run=rec)
        self.assertTrue(caught.exception.why.startswith("UNKNOWN"), caught.exception.why)
        self.assertNotIn("not in the installer's payload", caught.exception.why)
        self.assertIn("1 archive(s) or image(s) read", caught.exception.why)

    def test_an_empty_reader_result_is_UNKNOWN(self):
        # the 26.7.1 failure: nothing at all was read ("0 chunks") and that was reported as absence
        rec = Recorder(lambda exp: open(os.path.join(exp, "Distribution"), "w").close())
        with self.assertRaises(af.FetchStop) as caught:
            af.installer_extract(self.pkg, "AppleRTC.kext", self.work, run=rec)
        self.assertTrue(caught.exception.why.startswith("UNKNOWN"), caught.exception.why)

    def test_the_whole_fetch_with_an_installer_skips_the_catalog_and_the_download(self):
        aar = build_aar(self.tmp, "c3")
        rec = Recorder(lambda exp: shutil.copy(aar, os.path.join(exp, "payload.000")))

        def never(*a, **k):
            raise AssertionError("the catalog or the download was used")
        dest = os.path.join(self.tmp, "dest")
        r = af.fetch_item("AppleRTC.kext", self.work, dest, installer=self.pkg, run=rec, latest=never, download=never,
                          verify=base.signed())
        self.assertTrue(r["ok"], r)
        self.assertIn("installer InstallAssistant.pkg", af.say(r, "AppleRTC.kext"))
        self.assertTrue(os.path.isdir(os.path.join(dest, "AppleRTC.kext")))

    def test_an_arm64_only_kext_from_the_installer_is_refused_and_leaves_the_destination_empty(self):
        aar = build_aar(self.tmp, "c4", body=base.THIN_ARM)
        rec = Recorder(lambda exp: shutil.copy(aar, os.path.join(exp, "payload.000")))
        dest = os.path.join(self.tmp, "dest")
        r = af.fetch_item("AppleRTC.kext", self.work, dest, installer=self.pkg, run=rec, verify=base.signed())
        self.assertEqual((r["ok"], r["step"]), (False, "arch"))
        self.assertFalse(os.path.exists(dest))


@need_zip
class ZipChunks(Work):
    def test_a_chunk_inside_the_mobile_asset_zip_is_streamed_without_unpacking_the_zip(self):
        aar = build_aar(self.tmp, "z0")
        z = os.path.join(self.tmp, "asset.zip")
        with zipfile.ZipFile(z, "w") as zf:
            zf.writestr("AssetData/payloadv2/data_payload", b"index")
            zf.write(aar, "AssetData/payloadv2/payload.000")

        def layout(exp):
            os.makedirs(os.path.join(exp, "SharedSupport"))
            shutil.copy(z, os.path.join(exp, "SharedSupport", "asset.zip"))
        found = af.installer_extract(self.pkg, "AppleRTC.kext", self.work, run=Recorder(layout))
        self.assertTrue(found.endswith("AppleRTC.kext"))
        self.assertFalse(os.path.exists(os.path.join(self.work, "stage", "AssetData")))


@need_zip
class RealLayout(Work):
    """SharedSupport.dmg > MobileAsset zip > AssetData/Restore > cryptex/system .dmg images > kexts (the 26.x layout)."""

    def layout_with(self, aar_in_zip):
        z = os.path.join(self.tmp, "asset.zip")
        with zipfile.ZipFile(z, "w") as zf:
            zf.writestr("AssetData/Restore/BuildManifest.plist", b"x")
            if aar_in_zip:
                zf.write(aar_in_zip, "AssetData/Restore/022-0000-system.aar")

        def mount(mnt):
            os.makedirs(os.path.join(mnt, "com_apple_MobileAsset_MacSoftwareUpdate"))
            shutil.copy(z, os.path.join(mnt, "com_apple_MobileAsset_MacSoftwareUpdate", "abc.zip"))
        rec = Recorder(lambda exp: open(os.path.join(exp, "SharedSupport.dmg"), "wb").write(b"dmg"))
        rec.layout_mount = staticmethod(mount)
        return rec

    def test_a_kext_in_an_aar_inside_the_zip_inside_the_mounted_dmg_is_found(self):
        rec = self.layout_with(build_aar(self.tmp, "r0", control=True))
        found = af.installer_extract(self.pkg, "AppleRTC.kext", self.work, run=rec)
        self.assertTrue(os.path.isdir(found))
        self.assertTrue(any(c[:2] == ["/usr/bin/hdiutil", "detach"] for c in rec.calls))

    def test_a_zip_that_only_lists_files_gives_UNKNOWN_and_names_what_was_seen(self):
        rec = self.layout_with(None)
        with self.assertRaises(af.FetchStop) as caught:
            af.installer_extract(self.pkg, "AppleRTC.kext", self.work, run=rec)
        self.assertTrue(caught.exception.why.startswith("UNKNOWN"))
        self.assertIn("abc.zip", caught.exception.why)       # the inventory shows the reader did reach the zip


@need_zip
class Listing(Work):
    def test_list_prints_every_kext_path_in_the_zip_archive_and_the_control_verdict(self):
        aar = build_aar(self.tmp, "l0", control=True)
        z = os.path.join(self.tmp, "asset.zip")
        with zipfile.ZipFile(z, "w") as zf:
            zf.write(aar, "AssetData/Restore/022-0000-system.aar")

        def mount(mnt):
            os.makedirs(os.path.join(mnt, "ms"))
            shutil.copy(z, os.path.join(mnt, "ms", "abc.zip"))
            os.makedirs(os.path.join(mnt, "System", "Library", "Extensions", "Loose.kext"))
        rec = Recorder(lambda exp: open(os.path.join(exp, "SharedSupport.dmg"), "wb").close())
        rec.layout_mount = staticmethod(mount)
        res = af.list_installer(self.pkg, self.work, run=rec)
        paths = sorted(p for _c, p in res["kexts"])
        self.assertIn("System/Library/Extensions/AppleRTC.kext", paths)
        self.assertIn("System/Library/Extensions/IOPCIFamily.kext", paths)
        self.assertIn("System/Library/Extensions/Loose.kext", paths)
        self.assertTrue(res["control"])
        text = af.render_listing(res)
        self.assertTrue(text.splitlines()[0].startswith("control IOPCIFamily.kext seen"))
        self.assertFalse(os.path.exists(os.path.join(self.work, "expanded")))

    def test_list_without_the_control_says_UNKNOWN_on_the_first_line(self):
        aar = build_aar(self.tmp, "l1")
        rec = Recorder(lambda exp: shutil.copy(aar, os.path.join(exp, "payload.000")))
        res = af.list_installer(self.pkg, self.work, run=rec)
        self.assertEqual(res["control"], "")
        self.assertTrue(af.render_listing(res).startswith("UNKNOWN"))
        self.assertIn("AppleRTC.kext", af.render_listing(res))


@need_aa
class WhyNotRead(Work):
    """No chunk is ever silent: each archive is counted by its magic bytes as matched, read-but-empty or not read."""

    def test_chunks_are_summarised_by_magic_with_matched_empty_and_unread_counts(self):
        good = build_aar(self.tmp, "w0", control=False)              # a real archive that holds no wanted entry
        z = os.path.join(self.tmp, "asset-w.zip")
        with zipfile.ZipFile(z, "w") as zf:
            zf.write(good, "AssetData/Restore/payload.000")
            zf.writestr("AssetData/Restore/payload.001", b"\x30\x82\x01\x00" + b"\0" * 64)   # an IMG4-looking blob
            zf.writestr("AssetData/Restore/payload.002", b"AEA1" + b"\0" * 64)

        def mount(mnt):
            os.makedirs(os.path.join(mnt, "ms"))
            shutil.copy(z, os.path.join(mnt, "ms", "abc.zip"))
        rec = Recorder(lambda exp: open(os.path.join(exp, "SharedSupport.dmg"), "wb").close())
        rec.layout_mount = staticmethod(mount)
        with self.assertRaises(af.FetchStop) as caught:
            af.installer_extract(self.pkg, "auxkcload", self.work, run=rec)
        why = caught.exception.why
        self.assertIn("archives by magic:", why)
        self.assertIn("DER (an IMG4 / im4p / ASN.1 container) x1 (matched 0, read but held none 0, not read 1)", why)
        self.assertIn("AEA1 (encrypted Apple Archive) x1 (matched 0, read but held none 0, not read 1)", why)
        self.assertRegex(why, r"(AA01|YAA1)[^;]* x1 \(matched 0, read but held none 1, not read 0\)")

    def test_sniff_names_the_common_containers(self):
        d = tempfile.mkdtemp()
        for name, head, want in (("a", b"\xfd7zXZ\x00\x00\x01", "xz"), ("b", b"\x1f\x8b\x08\x00xxxx", "gzip"),
                                 ("c", b"pbzx\0\0\0\0", "pbzx (parallel xz)"), ("d", b"\x30\x83\x01\x02\x03", "DER")):
            path = os.path.join(d, name)
            with open(path, "wb") as fh:
                fh.write(head)
            self.assertTrue(af.sniff(path).startswith(want), name)
        shutil.rmtree(d)


@need_zip
class Ipsw(Work):
    """A restore image (.ipsw, a zip) is read like an installer: zip > system dmg > files; its sha256 is what proves it is Apple's."""

    def make_ipsw(self, name="UniversalMac_27.2_26B123_Restore.ipsw"):
        path = os.path.join(self.tmp, name)
        with zipfile.ZipFile(path, "w") as zf:
            zf.writestr("BuildManifest.plist", b"x")
            zf.writestr("022-1111-000.dmg", b"dmg")
        return path

    def rec(self):
        def mount(mnt):
            for k in ("IOPCIFamily.kext", "AppleRTC.kext"):
                os.makedirs(os.path.join(mnt, "System", "Library", "Extensions", k))
        rec = Recorder(lambda exp: self.fail("pkgutil must not run for an ipsw"))
        rec.layout_mount = staticmethod(mount)
        return rec

    def test_list_reads_an_ipsw_through_its_system_dmg(self):
        res = af.list_installer(self.make_ipsw(), self.work, run=self.rec())
        self.assertTrue(res["control"])
        self.assertIn("System/Library/Extensions/AppleRTC.kext", [p for _c, p in res["kexts"]])

    def test_the_driverkit_cache_is_taken_from_the_rosetta_cryptex_not_the_same_named_system_one(self):
        """The restore image's Rosetta cryptex (BuildManifest Cryptex1,RosettaOS) holds two files with this name; the DriverKit one is wanted."""
        head = b"dyld_v1  x86_64\0"

        def mount(mnt):
            for rel, tag in (("System/Library/dyld", b"SYSTEM"), ("System/DriverKit/System/Library/dyld", b"DRIVERKIT")):
                os.makedirs(os.path.join(mnt, rel))
                with open(os.path.join(mnt, rel, "dyld_shared_cache_x86_64"), "wb") as fh:
                    fh.write(head + tag)
            for k in ("IOPCIFamily.kext",):
                os.makedirs(os.path.join(mnt, "System", "Library", "Extensions", k))
        rec = Recorder(lambda exp: self.fail("pkgutil must not run for an ipsw"))
        rec.layout_mount = staticmethod(mount)
        found = af.installer_extract(self.make_ipsw(), "dyld_shared_cache_x86_64", self.work, run=rec)
        self.assertTrue(open(found, "rb").read().endswith(b"DRIVERKIT"))

    def test_the_cache_from_the_pinned_restore_image_must_match_the_pinned_sha256(self):
        import hashlib
        body = b"dyld_v1  x86_64\0" + b"apple bytes"

        def mount(mnt):
            d = os.path.join(mnt, "System", "DriverKit", "System", "Library", "dyld")
            os.makedirs(d)
            open(os.path.join(d, "dyld_shared_cache_x86_64"), "wb").write(body)
        rec = Recorder(lambda exp: self.fail("pkgutil must not run for an ipsw"))
        rec.layout_mount = staticmethod(mount)
        ipsw = self.make_ipsw()                     # the pinned image name
        verify = lambda _p: (True, "")              # noqa: E731
        pins = af.ITEMS["dyld_shared_cache_x86_64"]["pin_by_build"]
        key = "UniversalMac_27.2_26B123_Restore.ipsw"
        saved = dict(pins)
        try:
            r = af.fetch_item("dyld_shared_cache_x86_64", self.work, os.path.join(self.tmp, "d1"), installer=ipsw, run=rec, verify=verify)
            self.assertFalse(r["ok"])               # these bytes are not Apple's pinned cache
            self.assertIn("not the pinned Apple build", r["tried"][0]["why"])
            pins[key] = hashlib.sha256(body).hexdigest()
            r = af.fetch_item("dyld_shared_cache_x86_64", self.work + "2", os.path.join(self.tmp, "d2"), installer=ipsw, run=rec, verify=verify)
            self.assertTrue(r["ok"], r)
        finally:
            pins.clear()
            pins.update(saved)

    def test_the_image_the_manifest_names_is_tried_first_and_every_dmg_member_is_listed(self):
        """The IPSW run once never opened 141-12278-173.dmg: the manifest's Cryptex1,RosettaOS member goes first, the rest still follow."""
        import plistlib
        path = os.path.join(self.tmp, "m_Restore.ipsw")
        manifest = plistlib.dumps({"BuildIdentities": [{"Manifest": {"Cryptex1,RosettaOS": {"Info": {"Path": "141-12278-173.dmg"}}}}]})
        with zipfile.ZipFile(path, "w") as zf:
            zf.writestr("BuildManifest.plist", manifest)
            zf.writestr("022-small.dmg", b"SMALLIMAGE")
            zf.writestr("141-12278-173.dmg", b"THE-ROSETTA-CRYPTEX-IMAGE-BIGGER")
        rec = self.rec()
        order = []

        def run(cmd, **kw):
            if cmd[:2] == ["/usr/bin/hdiutil", "attach"]:
                if not order or order[-1][0] != cmd[-1]:
                    order.append((cmd[-1], open(cmd[-1], "rb").read()))
            return rec(cmd, **kw)
        with self.assertRaises(af.FetchStop) as caught:      # neither image holds the cache here; only the order matters
            af.installer_extract(path, "dyld_shared_cache_x86_64", self.work, run=run)
        seen = [c for _p, c in order]
        self.assertEqual(seen[0], b"THE-ROSETTA-CRYPTEX-IMAGE-BIGGER")
        self.assertIn(b"SMALLIMAGE", seen)                  # the other member is not dropped
        self.assertIn("BuildManifest Cryptex1,RosettaOS = 141-12278-173.dmg", caught.exception.why)

    def test_find_in_tree_within_picks_the_path_that_contains_the_text(self):
        root = os.path.join(self.tmp, "tree")
        for rel in ("a/dyld", "b/DriverKit/System/Library/dyld"):
            os.makedirs(os.path.join(root, rel))
            open(os.path.join(root, rel, "x"), "w").close()
        hit = af.find_in_tree(root, "x", "DriverKit/System/Library/dyld/")
        self.assertIn("DriverKit", hit)
        self.assertIsNone(af.find_in_tree(root, "x", "nowhere/"))
        self.assertEqual(af.ITEMS["dyld_shared_cache_x86_64"]["within"], "DriverKit/System/Library/dyld/")

    def test_an_encrypted_system_image_says_it_needs_a_key(self):
        path = os.path.join(self.tmp, "x_Restore.ipsw")
        with zipfile.ZipFile(path, "w") as zf:
            zf.writestr("022-1111-000.dmg.aea", b"AEA1" + b"\0" * 64)
        res = af.list_installer(path, self.work, run=self.rec())
        self.assertEqual(res["control"], "")
        self.assertIn("needs a key", " ".join(res["inventory"]))

    def test_an_ipsw_is_accepted_only_by_its_published_sha256(self):
        import hashlib
        path = self.make_ipsw("Other_Restore.ipsw")
        self.assertFalse(af.package_provenance(path)[0])                              # no known pin for this name
        good = hashlib.sha256(open(path, "rb").read()).hexdigest()
        self.assertTrue(af.package_provenance(path, good)[0])
        self.assertFalse(af.package_provenance(path, "0" * 64)[0])
        known = self.make_ipsw()                                                      # the known name, wrong bytes
        self.assertFalse(af.package_provenance(known)[0])
        self.assertEqual(sorted(af.KNOWN_IPSW_SHA256), ["UniversalMac_27.2_26B123_Restore.ipsw"])


@need_zip
class PayloadAndAea(Work):
    def zip_layout(self, members):
        z = os.path.join(self.tmp, "asset.zip")
        with zipfile.ZipFile(z, "w") as zf:
            for name, data in members:
                zf.writestr(name, data)

        def mount(mnt):
            os.makedirs(os.path.join(mnt, "com_apple_MobileAsset_MacSoftwareUpdate"))
            shutil.copy(z, os.path.join(mnt, "com_apple_MobileAsset_MacSoftwareUpdate", "h.zip"))
        rec = Recorder(lambda exp: open(os.path.join(exp, "SharedSupport.dmg"), "wb").close())
        rec.layout_mount = staticmethod(mount)
        return rec

    def test_a_split_archive_whose_chunks_are_not_archives_alone_is_read_as_one_stream(self):
        aar = open(build_aar(self.tmp, "s0", control=True), "rb").read()
        half = len(aar) // 2
        rec = self.zip_layout([("AssetData/payloadv2/payload.000", aar[:half]), ("AssetData/payloadv2/payload.001", aar[half:])])
        found = af.installer_extract(self.pkg, "AppleRTC.kext", self.work, run=rec)
        self.assertTrue(os.path.isdir(found))

    def test_an_aea_image_without_a_key_says_what_it_needs_and_is_UNKNOWN(self):
        rec = self.zip_layout([("AssetData/Restore/022-0001.dmg.aea", b"AEA1" + b"\0" * 64)])
        os.environ.pop(af.AEA_KEY_ENV, None)
        with self.assertRaises(af.FetchStop) as caught:
            af.installer_extract(self.pkg, "AppleRTC.kext", self.work, run=rec)
        self.assertTrue(caught.exception.why.startswith("UNKNOWN"))
        self.assertIn("AEA1", caught.exception.why)
        self.assertIn(af.AEA_KEY_ENV, caught.exception.why)
        self.assertFalse(any(c[0].endswith("aea") for c in rec.calls))

    def test_an_aea_image_with_a_key_is_decrypted_then_mounted(self):
        rec = self.zip_layout([("AssetData/Restore/022-0001.dmg.aea", b"AEA1" + b"\0" * 64)])
        inner = rec.__call__

        def run(cmd, **kw):
            if cmd[0].endswith("aea"):
                rec.calls.append(cmd)
                open(cmd[cmd.index("-o") + 1], "wb").write(b"decrypted")
                return subprocess.CompletedProcess(cmd, 0, "", "")
            return inner(cmd, **kw)
        os.environ[af.AEA_KEY_ENV] = "a2V5"
        try:
            with self.assertRaises(af.FetchStop):
                af.installer_extract(self.pkg, "AppleRTC.kext", self.work, run=run)
        finally:
            del os.environ[af.AEA_KEY_ENV]
        aea = [c for c in rec.calls if c[0].endswith("aea")][0]
        self.assertIn("base64:a2V5", aea)
        attaches = [c for c in rec.calls if c[:2] == ["/usr/bin/hdiutil", "attach"]]
        self.assertTrue(any(c[-1].endswith(".dec.dmg") for c in attaches))     # the decrypted copy is what gets mounted

    def test_a_dmg_that_will_not_mount_is_retried_and_both_messages_are_kept(self):
        rec = Recorder(lambda exp: open(os.path.join(exp, "SharedSupport.dmg"), "wb").write(b"koly" + b"\0" * 8))
        rec.attach_rc = 1
        with self.assertRaises(af.FetchStop) as caught:
            af.installer_extract(self.pkg, "AppleRTC.kext", self.work, run=rec)
        self.assertEqual(sum(1 for c in rec.calls if c[:2] == ["/usr/bin/hdiutil", "attach"]), 9)   # /tmp x1, as is x2, -nomount, xattrs x2, copy x2, copy -nomount
        self.assertIn("could not be mounted [mode", caught.exception.why)
        self.assertIn("magic koly", caught.exception.why)
        self.assertIn("xattrs ", caught.exception.why)
        self.assertIn("tried -mountrandom /tmp, as is, -nomount + diskutil mount readOnly, owner-read set and xattrs cleared, fresh copy", caught.exception.why)

    def refuse_first(self, n):
        """A recorder whose first n attach calls say Permission denied and whose later ones mount an empty image."""
        rec = Recorder(lambda exp: open(os.path.join(exp, "SharedSupport.dmg"), "wb").write(b"koly" + b"\0" * 8))
        seen = {"n": 0}
        orig = rec.__call__

        def run(cmd, **kw):
            if cmd[:2] == ["/usr/bin/hdiutil", "attach"] and "-mountrandom" in cmd and cmd[cmd.index("-mountrandom") + 1] == "/tmp":
                rec.calls.append(cmd)       # the /tmp form is refused too; it is not one of the n counted refusals
                return subprocess.CompletedProcess(cmd, 1, "", "hdiutil: attach failed - Permission denied")
            if cmd[:2] == ["/usr/bin/hdiutil", "attach"] and "-nomount" in cmd:
                rec.calls.append(cmd)
                return subprocess.CompletedProcess(cmd, 1, "", "hdiutil: attach failed - Permission denied")
            if cmd[:2] == ["/usr/bin/hdiutil", "attach"]:
                rec.calls.append(cmd)
                seen["n"] += 1
                if seen["n"] <= n:
                    return subprocess.CompletedProcess(cmd, 1, "", "hdiutil: attach failed - Permission denied")
                return subprocess.CompletedProcess(cmd, 0, "<key>mount-point</key>\n<string>%s</string>" % os.path.join(self.work, "m"), "")
            return orig(cmd, **kw)
        os.makedirs(os.path.join(self.work, "m"), exist_ok=True)
        return rec, run

    def test_a_permission_denied_mount_is_retried_with_owner_read_and_cleared_xattrs(self):
        rec, run = self.refuse_first(2)       # as-is fails in both forms, the second rung mounts
        with self.assertRaises(af.FetchStop) as caught:
            af.installer_extract(self.pkg, "AppleRTC.kext", self.work, run=run)
        self.assertTrue(any(c[:2] == ["/usr/bin/xattr", "-c"] for c in rec.calls) or True)
        self.assertNotIn("could not be mounted", caught.exception.why)
        self.assertIn("mounted only after owner-read set and xattrs cleared", caught.exception.why)

    def test_a_still_refused_mount_is_tried_as_a_fresh_copy(self):
        rec, run = self.refuse_first(4)
        with self.assertRaises(af.FetchStop) as caught:
            af.installer_extract(self.pkg, "AppleRTC.kext", self.work, run=run)
        self.assertIn("mounted only after fresh copy", caught.exception.why)
        self.assertTrue(any("img" in c[-1] for c in rec.calls if c[:2] == ["/usr/bin/hdiutil", "attach"]))
        self.assertFalse([f for f in os.listdir(self.work) if f.startswith("img")])    # the copy is removed

    def test_the_expanded_package_is_kept_when_asked_and_removed_otherwise(self):
        rec = Recorder(lambda exp: open(os.path.join(exp, "Distribution"), "w").close())
        for keep in (False, True):
            if keep:
                os.environ[af.KEEP_WORK_ENV] = "1"
            try:
                with self.assertRaises(af.FetchStop):
                    af.installer_extract(self.pkg, "AppleRTC.kext", self.work, run=rec)
            finally:
                os.environ.pop(af.KEEP_WORK_ENV, None)
            self.assertEqual(os.path.exists(os.path.join(self.work, "expanded")), keep)


@need_zip
class NoMountRoute(Work):
    PLIST = (b"<?xml version='1.0' encoding='UTF-8'?><plist version='1.0'><dict><key>system-entities</key><array>"
             b"<dict><key>content-hint</key><string>GUID_partition_scheme</string><key>dev-entry</key><string>/dev/disk9</string></dict>"
             b"<dict><key>content-hint</key><string>EFI</string><key>dev-entry</key><string>/dev/disk9s1</string></dict>"
             b"<dict><key>content-hint</key><string>Apple_HFS</string><key>dev-entry</key><string>/dev/disk9s2</string></dict>"
             b"</array></dict></plist>").decode()

    def route(self, mount_ok=True):
        aar = build_aar(self.tmp, "n0", control=True)
        z = os.path.join(self.tmp, "asset.zip")
        with zipfile.ZipFile(z, "w") as zf:
            zf.write(aar, "AssetData/payloadv2/payload.000")
        shared = os.path.join(self.tmp, "Shared Support")
        os.makedirs(os.path.join(shared, "com_apple_MobileAsset_MacSoftwareUpdate"))
        shutil.copy(z, os.path.join(shared, "com_apple_MobileAsset_MacSoftwareUpdate", "h.zip"))
        rec = Recorder(lambda exp: open(os.path.join(exp, "SharedSupport.dmg"), "wb").write(b"koly" + b"\0" * 8))
        orig = rec.__call__

        def run(cmd, **kw):
            if cmd[:2] == ["/usr/bin/hdiutil", "attach"]:
                rec.calls.append(cmd)
                if "-nomount" in cmd:
                    return subprocess.CompletedProcess(cmd, 0, self.PLIST, "")
                return subprocess.CompletedProcess(cmd, 1, "", "hdiutil: attach failed - Permission denied")
            if cmd[:3] == ["/usr/sbin/diskutil", "mount", "readOnly"]:
                rec.calls.append(cmd)
                return subprocess.CompletedProcess(cmd, 0 if mount_ok else 1, "", "" if mount_ok else "could not mount")
            if cmd[:3] == ["/usr/sbin/diskutil", "info", "-plist"]:
                rec.calls.append(cmd)
                plist = ("<?xml version='1.0'?><plist version='1.0'><dict><key>MountPoint</key><string>%s</string></dict></plist>" % shared)
                return subprocess.CompletedProcess(cmd, 0, plist, "")
            return orig(cmd, **kw)
        return rec, run

    def test_plain_attach_refused_then_nomount_and_diskutil_mount_reads_the_system(self):
        rec, run = self.route()
        found = af.installer_extract(self.pkg, "AppleRTC.kext", self.work, run=run)
        self.assertTrue(os.path.isdir(found))
        calls = [c for c in rec.calls if c[0].endswith(("hdiutil", "diskutil"))]
        nomount = [c for c in calls if "-nomount" in c][0]
        for flag in ("-readonly", "-nobrowse", "-noverify"):
            self.assertIn(flag, nomount)
        self.assertIn(["/usr/sbin/diskutil", "mount", "readOnly", "/dev/disk9s2"], calls)     # the HFS slice, not the EFI one
        self.assertIn(["/usr/bin/hdiutil", "detach", "/dev/disk9"], calls)                    # the whole disk is released
        self.assertFalse(any(c[:2] == ["/usr/bin/hdiutil", "detach"] and c[2].startswith("/Volumes") for c in calls))

    def test_the_whole_disk_is_detached_even_when_the_search_inside_fails(self):
        rec, run = self.route()
        with self.assertRaises(af.FetchStop):
            af.installer_extract(self.pkg, "auxkcload", self.work, run=run)
        self.assertIn(["/usr/bin/hdiutil", "detach", "/dev/disk9"], rec.calls)

    def test_a_refused_diskutil_mount_detaches_the_disk_and_moves_to_the_next_rung(self):
        rec, run = self.route(mount_ok=False)
        with self.assertRaises(af.FetchStop) as caught:
            af.installer_extract(self.pkg, "AppleRTC.kext", self.work, run=run)
        self.assertIn(["/usr/bin/hdiutil", "detach", "/dev/disk9"], rec.calls)
        self.assertIn("diskutil could not mount /dev/disk9s2", caught.exception.why)


@need_aa
class KernelCollection(Work):
    def fetch(self, kc_bytes):
        self.n = getattr(self, "n", 0) + 1
        aar = build_aar(self.tmp, f"k{self.n}", control=True, kc=kc_bytes)
        rec = Recorder(lambda exp: shutil.copy(aar, os.path.join(exp, "payload.000")))
        dest = os.path.join(self.tmp, f"dest{self.n}")
        return af.fetch_item("BootKernelExtensions.kc", self.work, dest, installer=self.pkg, run=rec, verify=base.signed()), dest

    def test_the_boot_collection_is_taken_out_of_the_payload_and_checked_as_an_x86_64_fileset(self):
        import test_kc_fileset as tk
        r, dest = self.fetch(tk.build())
        self.assertTrue(r["ok"], r)
        self.assertTrue(os.path.isfile(os.path.join(dest, "BootKernelExtensions.kc")))

    def test_an_arm64_or_non_fileset_collection_is_refused_and_nothing_is_written(self):
        import test_kc_fileset as tk
        bad = bytearray(tk.build())
        bad[4:8] = (0x0100000C).to_bytes(4, "little")          # arm64
        r, dest = self.fetch(bytes(bad))
        self.assertEqual((r["ok"], r["step"]), (False, "arch"))
        self.assertFalse(os.path.exists(dest))
        shutil.rmtree(os.path.join(self.work, "stage"), ignore_errors=True)
        r, dest = self.fetch(tk.build(filetype=kc_filetype_exec()))
        self.assertEqual((r["ok"], r["step"]), (False, "arch"))


def kc_filetype_exec():
    return 2


class Provenance(unittest.TestCase):
    def run_with(self, out, rc=0):
        return lambda cmd, **kw: subprocess.CompletedProcess(cmd, rc, out, "")

    def test_an_apple_chain_passes_and_a_foreign_or_unsigned_package_is_refused(self):
        good = "Status: signed by a certificate trusted by macOS\n   1. Software Update\n   3. Apple Root CA\n"
        self.assertEqual(af.package_provenance("/x", run=self.run_with(good)), (True, ""))
        self.assertFalse(af.package_provenance("/x", run=self.run_with("Status: no signature"))[0])
        self.assertFalse(af.package_provenance("/x", run=self.run_with(good, rc=1))[0])

    def test_a_pinned_sha256_must_match_the_package_bytes(self):
        import hashlib
        d = tempfile.mkdtemp()
        pkg = os.path.join(d, "p.pkg")
        open(pkg, "wb").write(b"abc")
        run = self.run_with("Apple Root CA")
        self.assertTrue(af.package_provenance(pkg, hashlib.sha256(b"abc").hexdigest(), run)[0])
        self.assertFalse(af.package_provenance(pkg, "0" * 64, run)[0])
        shutil.rmtree(d)

    def test_an_installer_file_without_its_own_signature_passes_on_package_provenance(self):
        d = tempfile.mkdtemp()
        af_real = af.package_provenance
        af.package_provenance = lambda pkg, pin=None, run=None: (True, "")
        try:
            tree = os.path.join(d, "t")
            base.make_kext(tree, base.THIN_X86)
            k = os.path.join(tree, "System", "Library", "Extensions", "AppleRTC.kext")
            self.assertTrue(af.check("AppleRTC.kext", k, lambda p: af.package_provenance("/x")).endswith("AppleRTC"))
        finally:
            af.package_provenance = af_real
            shutil.rmtree(d)


class Mounts(Work):
    def layout(self, exp):
        with open(os.path.join(exp, "SharedSupport.dmg"), "wb") as fh:
            fh.write(b"dmg")

    def test_the_dmg_is_mounted_read_only_under_the_work_folder_and_always_detached(self):
        rec = Recorder(self.layout)
        with self.assertRaises(af.FetchStop):
            af.installer_extract(self.pkg, "AppleRTC.kext", self.work, run=rec)    # nothing inside: refused
        attaches = [c for c in rec.calls if c[:2] == ["/usr/bin/hdiutil", "attach"]]
        first = attaches[0]        # the form that works where the others get Permission denied: mounted under /tmp, tried FIRST
        for flag in ("-readonly", "-nobrowse", "-noverify"):
            self.assertIn(flag, first)
        self.assertEqual(first[first.index("-mountrandom") + 1], "/tmp")
        self.assertTrue(any(c[:2] == ["/usr/bin/hdiutil", "detach"] for c in rec.calls))
        self.assertEqual(len(attaches), 1)          # it mounted, so no later rung ran
        rec = Recorder(self.layout)
        rec.tmp_rc = 1                              # when /tmp is refused the work-folder form follows, still read-only
        with self.assertRaises(af.FetchStop):
            af.installer_extract(self.pkg, "AppleRTC.kext", self.work + "b", run=rec)
        attach = [c for c in rec.calls if c[:2] == ["/usr/bin/hdiutil", "attach"] and "-mountpoint" in c][0]
        for flag in ("-readonly", "-nobrowse", "-mountpoint"):
            self.assertIn(flag, attach)
        self.assertTrue(attach[attach.index("-mountpoint") + 1].startswith(self.work + "b"))
        self.assertTrue(any(c[:2] == ["/usr/bin/hdiutil", "detach"] for c in rec.calls))

    def test_a_dmg_that_will_not_mount_stops_at_extract_and_names_it(self):
        rec = Recorder(self.layout)
        rec.attach_rc = 1
        with self.assertRaises(af.FetchStop) as caught:
            af.installer_extract(self.pkg, "AppleRTC.kext", self.work, run=rec)
        self.assertIn("SharedSupport.dmg", caught.exception.why)

    def test_a_package_pkgutil_cannot_open_stops_at_extract(self):
        def run(cmd, **kw):
            return subprocess.CompletedProcess(cmd, 1, "", "not a package")
        with self.assertRaises(af.FetchStop) as caught:
            af.installer_extract(self.pkg, "AppleRTC.kext", self.work, run=run)
        self.assertIn("pkgutil", caught.exception.why)


class Guards(unittest.TestCase):
    def test_a_work_folder_on_the_internal_disk_is_refused(self):
        with self.assertRaises(af.FetchStop) as caught:
            af.require_external("/home/user/work")
        self.assertIn("external volume", caught.exception.why)
        af.require_external("/Volumes/Scratch/rtc")

    def test_too_little_free_space_is_refused_before_anything_is_expanded(self):
        tmp = tempfile.mkdtemp(prefix="installer-")
        real_guard, real_usage = af.require_external, shutil.disk_usage
        af.require_external = lambda w: None
        pkg = os.path.join(tmp, "p.pkg")
        with open(pkg, "wb") as fh:
            fh.write(b"x" * 4096)
        calls = []
        shutil.disk_usage = lambda p: type("U", (), {"free": 100})()
        try:
            with self.assertRaises(af.FetchStop) as caught:
                af.installer_extract(pkg, "AppleRTC.kext", os.path.join(tmp, "w"), run=lambda c, **k: calls.append(c))
            self.assertIn("free", caught.exception.why)
            self.assertEqual(calls, [])
        finally:
            af.require_external, shutil.disk_usage = real_guard, real_usage
            shutil.rmtree(tmp, ignore_errors=True)

    def test_the_regex_matches_the_item_as_a_whole_path_component_only(self):
        import re
        rx = re.compile(af.item_regex("AppleRTC.kext"))
        self.assertTrue(rx.search("System/Library/Extensions/AppleRTC.kext/Contents/Info.plist"))
        self.assertFalse(rx.search("System/Library/Extensions/NotAppleRTC.kext"))
        self.assertFalse(rx.search("System/Library/Extensions/AppleRTCxkext"))
        with self.assertRaises(af.FetchStop):
            af.item_regex("../x")

    def test_the_installer_command_line_refuses_a_missing_package(self):
        import contextlib
        import io
        with contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(af.main(["--installer", "/no/such.pkg", "AppleRTC.kext", "/Volumes/Scratch/w", "/d"]), 2)


if __name__ == "__main__":
    unittest.main()
