"""The DriverKit dyld cache is Apple's file: the kit holds a manifest row and a recipe, the app fetches Apple's copy and applies
the recipe, and the system installer keeps an installed cache that is the recipe's file, else takes it from the folder
NMX_APPLE_FETCHED names, and dies without either."""
import contextlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
sys.path[0:0] = [os.path.join(ROOT, "tools", g) for g in ("build", "check", "corpus")]
import test_v3_macos27 as t27  # noqa: E402
import dsc_patch as tool  # noqa: E402
import v3_kit  # noqa: E402
from p1401 import apple_fetch as af  # noqa: E402
from p1401 import dsc_sign, v3_macos27  # noqa: E402
from test_dsc_header import make_cache  # noqa: E402

NAME = "dyld_shared_cache_x86_64"
RECIPE_REL = "system/driverkit/dsc-recipe.json"
INSTALLER = os.path.join(ROOT, "kit", "system", "install-system.sh")


class Wiring(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="dscwire-")
        self.f = t27.Fixture(self.tmp)

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def made(self):
        out = os.path.join(self.tmp, "kit2")
        with contextlib.redirect_stdout(io.StringIO()):
            v3_kit.make(self.f.ref_path, self.f.ref_kexts, out)
        with open(os.path.join(out, "v3-kit.json")) as fh:
            return out, json.load(fh)

    def test_make_names_the_cache_as_a_fetch_row_and_carries_no_copy_of_it(self):
        out, m = self.made()
        rows = [r for r in m["apple_fetch"] if r["name"] == NAME]
        self.assertEqual(len(rows), 1)
        self.assertEqual((rows[0]["kind"], rows[0]["from"], rows[0]["recipe"]), ("file", "apple", RECIPE_REL))
        self.assertEqual(rows[0]["sha256"], v3_kit.CACHE_BASE_SHA256)
        self.assertIn("restore image", rows[0]["src"])
        found = [n for _d, _s, fs in os.walk(out) for n in fs if n == NAME]
        self.assertEqual(found, [])                                   # no copy of the file in the package
        self.assertEqual(v3_kit.apple_code_scan(out), [])

    def test_the_recipe_the_repo_ships_is_the_one_the_row_and_the_pin_name(self):
        rec = json.load(open(os.path.join(ROOT, "kit", RECIPE_REL)))
        self.assertEqual(rec["base_sha256"], v3_kit.CACHE_BASE_SHA256)
        self.assertEqual(rec["base_sha256"], af.ITEMS[NAME]["pin_by_build"]["UniversalMac_27.2_26B123_Restore.ipsw"])
        self.assertTrue(os.path.isfile(os.path.join(ROOT, "kit", "system", "driverkit", "dsc-recipe.json")))
        self.assertFalse(os.path.exists(os.path.join(ROOT, "kit", "system", "driverkit", NAME)))      # and never the Apple file

    def test_a_kit_that_carries_the_cache_next_to_its_row_is_refused_at_load(self):
        out, m = self.made()
        v3_macos27.load_kit(out)                                       # the made kit loads
        os.makedirs(os.path.join(out, "system", "driverkit"))
        open(os.path.join(out, "system", "driverkit", NAME), "wb").write(b"x")
        with self.assertRaises(v3_macos27.KitError) as caught:
            v3_macos27.load_kit(out)
        self.assertIn("Apple's", str(caught.exception))

    def test_a_missing_recipe_is_refused_where_it_is_used(self):
        out, m = self.made()
        kit = v3_macos27.load_kit(out)
        kit["_path"] = out
        fetch = lambda item, w, d: (os.makedirs(d, exist_ok=True), open(os.path.join(d, item), "wb").write(b"x"),   # noqa: E731
                                    {"ok": True, "path": os.path.join(d, item), "sha256": "x", "major": 27, "version": "27.2"})[2]
        with self.assertRaises(v3_macos27.KitError) as caught:
            v3_macos27.fetch_missing(kit, os.path.join(self.tmp, "ap"), os.path.join(self.tmp, "w"), [], fetch=fetch)
        self.assertIn("recipe was refused", str(caught.exception))


class FetchStep(unittest.TestCase):
    """fetch_missing with a planted base cache and a planted recipe made from it."""

    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="dscfetch-")
        self.f = t27.Fixture(self.tmp)
        self.base = os.path.join(self.tmp, "base")
        patched = os.path.join(self.tmp, "patched")
        make_cache(self.base, pad=b"\0" * 8192)
        data = bytearray(open(self.base, "rb").read())
        data[0x1100], data[0x2100] = 0xAA, 0xBB
        open(patched, "wb").write(bytes(data))
        self.recipe = tool.make_recipe(self.base, patched)
        self.kp = self.f.kit_path
        os.makedirs(os.path.join(self.kp, "system", "driverkit"))
        json.dump(self.recipe, open(os.path.join(self.kp, RECIPE_REL), "w"))
        with open(os.path.join(self.kp, "v3-kit.json")) as fh:
            m = json.load(fh)
        m["apple_fetch"] = [{"name": NAME, "kind": "file", "from": "apple", "src": "the macOS 27 restore image", "fallback": None,
                             "sha256": self.recipe["base_sha256"], "recipe": RECIPE_REL}]
        m["system"] = {"dir": "system", "installer": "install-system.sh"}
        open(os.path.join(self.kp, "system", "install-system.sh"), "w").write("#!/bin/bash\n")
        json.dump(m, open(os.path.join(self.kp, "v3-kit.json"), "w"))
        self.kit = v3_macos27.load_kit(self.kp)
        self.kit["_path"] = self.kp
        self.apple = os.path.join(self.tmp, "apple")
        self.work = os.path.join(self.tmp, "work")
        os.makedirs(self.work)

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def fetcher(self, body=None):
        def run(item, work, dest):
            os.makedirs(dest, exist_ok=True)
            path = os.path.join(dest, item)
            with open(path, "wb") as fh:
                fh.write(open(self.base, "rb").read() if body is None else body)
            return {"ok": True, "path": path, "sha256": "x", "major": 27, "version": "27.2"}
        return run

    def test_the_fetched_base_gets_the_recipe_applied_and_is_signed(self):
        notices = []
        v3_macos27.fetch_missing(self.kit, self.apple, self.work, notices, fetch=self.fetcher())
        out = open(os.path.join(self.apple, NAME), "rb").read()
        self.assertEqual((out[0x1100], out[0x2100]), (0xAA, 0xBB))
        self.assertTrue(dsc_sign.check_bytes(out))
        self.assertTrue(any("recipe applied" in n for n in notices))
        self.assertFalse(os.path.exists(os.path.join(self.work, "raw-" + NAME)))      # the unpatched copy is not left around
        calls = []
        v3_macos27.fetch_missing(self.kit, self.apple, self.work, [], fetch=lambda *a: calls.append(a))
        self.assertEqual(calls, [])                                                       # already there: not fetched again

    def test_a_base_that_is_not_the_pinned_one_is_refused_and_nothing_reaches_the_folder(self):
        other = bytearray(open(self.base, "rb").read())
        other[0x2F00] ^= 1
        with self.assertRaises(v3_macos27.KitError) as caught:
            v3_macos27.fetch_missing(self.kit, self.apple, self.work, [], fetch=self.fetcher(bytes(other)))
        self.assertIn("not the base", str(caught.exception))
        self.assertFalse(os.path.exists(os.path.join(self.apple, NAME)))

    def test_a_failed_fetch_stops_the_build_there_is_no_stand_in(self):
        with self.assertRaises(v3_macos27.KitError) as caught:
            v3_macos27.fetch_missing(self.kit, self.apple, self.work, [], fetch=lambda *a: {"ok": False, "step": "extract", "why": "no", "tried": []})
        self.assertIn("no stand-in", str(caught.exception))
        self.assertFalse(os.path.exists(os.path.join(self.apple, NAME)))

    def test_no_folder_for_apples_files_stops_with_the_setting_to_make(self):
        saved = {k: os.environ.pop(k, None) for k in ("NMX_APPLE_FETCHED", "NMX_APPLE_WORK")}
        try:
            with self.assertRaises(v3_macos27.KitError) as caught:
                v3_macos27.fetch_missing(self.kit, "", "", [])
        finally:
            for k, v in saved.items():
                if v is not None:
                    os.environ[k] = v
        self.assertIn("NMX_APPLE_FETCHED", str(caught.exception))

    def test_the_build_needs_the_patched_file_with_an_intact_signature(self):
        with self.assertRaises(v3_macos27.KitError):
            v3_macos27._fetched_files(self.kit, self.apple, [])                        # missing
        v3_macos27.fetch_missing(self.kit, self.apple, self.work, [], fetch=self.fetcher())
        changes = []
        v3_macos27._fetched_files(self.kit, self.apple, changes)
        self.assertEqual(changes, [{"v3": "apple file ready", "file": NAME}])
        path = os.path.join(self.apple, NAME)
        data = bytearray(open(path, "rb").read())
        data[0x2100] ^= 1                                                                # a body byte changed after signing
        open(path, "wb").write(bytes(data))
        with self.assertRaises(v3_macos27.KitError):
            v3_macos27._fetched_files(self.kit, self.apple, [])


class InstallerStep(unittest.TestCase):
    """The real text of kit/system/install-system.sh between the "3a" banner and the next file it checks, run with stubs."""

    def block(self):
        text = open(INSTALLER).read()
        a = text.index('echo "== 3a.')
        b = text.index('CHG="$HERE/lib/charging-init.dylib"')
        return text[a:b]

    def run_block(self, env_apple, create, installed=None, good=True):
        """create: a fetched file in NMX_APPLE_FETCHED; installed: bytes already at the target's DriverKit path;
        good: whether the planted recipe's final hash is the fetched file's."""
        import hashlib  # noqa: PLC0415
        tmp = tempfile.mkdtemp(prefix="dscinst-")
        self.addCleanup(shutil.rmtree, tmp, ignore_errors=True)
        body = b"x"
        if create:
            os.makedirs(os.path.join(tmp, "ap"))
            open(os.path.join(tmp, "ap", NAME), "wb").write(body)
        here = os.path.join(tmp, "kit")
        os.makedirs(os.path.join(here, "driverkit"))
        fin = hashlib.sha256(body if good else b"other").hexdigest()
        open(os.path.join(here, "driverkit", "dsc-recipe.json"), "w").write('{"final_sha256": "%s"}' % fin)
        sysroot = os.path.join(tmp, "sys")
        if installed is not None:
            d = os.path.join(sysroot, "System/DriverKit/System/Library/dyld")
            os.makedirs(d)
            open(os.path.join(d, NAME), "wb").write(installed)
        script = ('die() { echo "STOP: $*"; exit 1; }\nadd() { echo "ADD $1 $2 $3"; }\n'
                  f'HERE={here}\nr() {{ printf "%s" "{sysroot}$1"; }}\n' + self.block())
        env = {"PATH": os.environ["PATH"]}
        if env_apple:
            env["NMX_APPLE_FETCHED"] = os.path.join(tmp, "ap")
        r = subprocess.run(["/bin/bash", "-c", script], capture_output=True, text=True, env=env, timeout=20)
        return r, tmp

    def test_it_takes_the_cache_from_the_folder_the_app_names(self):
        r, tmp = self.run_block(True, True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn(f"ADD 644 {tmp}/ap/{NAME} /System/DriverKit/System/Library/dyld/{NAME}", r.stdout)

    def test_an_installed_cache_that_is_the_recipes_file_is_kept(self):
        r, _ = self.run_block(False, False, installed=b"x")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("in place and the recipe's file; kept", r.stdout)
        self.assertNotIn("ADD", r.stdout)

    def test_an_installed_cache_that_is_not_the_recipes_file_is_not_kept(self):
        r, _ = self.run_block(False, False, installed=b"something else")
        self.assertEqual(r.returncode, 1)
        self.assertIn("STOP: the DriverKit cache is missing", r.stdout)

    def test_a_fetched_file_that_is_not_the_recipes_file_is_refused(self):
        r, _ = self.run_block(True, True, good=False)
        self.assertEqual(r.returncode, 1)
        self.assertNotIn("ADD", r.stdout)

    def test_it_dies_with_a_plain_message_when_there_is_none(self):
        r, _ = self.run_block(False, False)
        self.assertEqual(r.returncode, 1)
        self.assertIn("STOP: the DriverKit cache is missing", r.stdout)
        self.assertNotIn("ADD", r.stdout)

    def test_the_package_script_no_longer_reads_a_driverkit_file_of_its_own(self):
        text = open(INSTALLER).read()
        self.assertNotIn('$HERE/driverkit/dyld_shared_cache_x86_64', text)
        self.assertEqual(subprocess.run(["/bin/bash", "-n", INSTALLER]).returncode, 0)


if __name__ == "__main__":
    unittest.main()
