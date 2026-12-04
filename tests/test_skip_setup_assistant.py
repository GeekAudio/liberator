"""kit/laydown/skip-setup-assistant.sh on a fake Data volume in a temp folder.

The script needs PlistBuddy, so the arms are skipped with a SKIP reason elsewhere. Home folders here belong to the user
running the test; the user-id floor is moved with SKIPBUDDY_MIN_UID to stand in for a system account.
"""
import os
import plistlib
import shutil
import stat
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCRIPT = os.path.join(ROOT, "kit", "laydown", "skip-setup-assistant.sh")
PB = "/usr/libexec/PlistBuddy"
VER, BUILD = "27.2", "26B123"
NAME = "com.apple.SetupAssistant.plist"


@unittest.skipUnless(os.path.exists(PB), "SKIP: PlistBuddy is missing (not macOS)")
class SkipSetupAssistant(unittest.TestCase):
    def setUp(self):
        self.data = tempfile.mkdtemp(prefix="skipbuddy-")

    def tearDown(self):
        shutil.rmtree(self.data, ignore_errors=True)

    def home(self, name, record=None, library=True):
        h = os.path.join(self.data, "Users", name)
        os.makedirs(os.path.join(h, "Library", "Preferences") if library else h)
        if record is not None:
            with open(os.path.join(h, "Library", "Preferences", NAME), "wb") as fh:
                plistlib.dump(record, fh)
        return h

    def run_script(self, min_uid=None, ver=VER, build=BUILD):
        env = dict(os.environ)
        if min_uid is not None:
            env["SKIPBUDDY_MIN_UID"] = str(min_uid)
        return subprocess.run(["/bin/bash", SCRIPT, self.data, ver, build], capture_output=True, text=True, env=env)

    def record(self, home):
        with open(os.path.join(home, "Library", "Preferences", NAME), "rb") as fh:
            return plistlib.load(fh)

    def test_a_carried_over_account_gets_the_cookie_and_a_completed_record(self):
        h = self.home("alex", {"LastSeenBuddyBuildVersion": "25G241", "LastSeenCloudProductVersion": "26.4"})
        r = self.run_script()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("written=1", r.stdout)
        self.assertTrue(os.path.isfile(os.path.join(h, ".skipbuddy")))
        self.assertEqual(os.path.getsize(os.path.join(h, ".skipbuddy")), 0)
        rec = self.record(h)
        self.assertEqual(rec["LastSeenBuddyBuildVersion"], BUILD)
        self.assertEqual(rec["LastSeenCloudProductVersion"], VER)     # a 26 stamp is raised
        self.assertIs(rec["DidSeeSiriSetup"], True)
        self.assertIs(rec["MiniBuddyShouldLaunchToResumeSetup"], False)

    def test_owner_and_mode_are_the_users_and_0644_and_no_temporary_file_is_left(self):
        h = self.home("alex")
        self.run_script()
        for p in (os.path.join(h, ".skipbuddy"), os.path.join(h, "Library", "Preferences", NAME)):
            st = os.stat(p)
            self.assertEqual(stat.S_IMODE(st.st_mode), 0o644, p)
            self.assertEqual(st.st_uid, os.getuid(), p)
        self.assertEqual([n for n in os.listdir(h) if "nullmoth-new" in n], [])
        self.assertEqual([n for n in os.listdir(os.path.join(h, "Library", "Preferences")) if "nullmoth-new" in n], [])

    def test_keys_already_in_the_record_are_kept(self):
        h = self.home("alex", {"DidSeeSiriSetup": False, "SomethingElse": "mine", "LastSeenBuddyBuildVersion": "25G241",
                               "LastSeenSyncProductVersion": "26.1"})
        self.run_script()
        rec = self.record(h)
        self.assertIs(rec["DidSeeSiriSetup"], False)          # a bool already there is not overwritten
        self.assertEqual(rec["SomethingElse"], "mine")
        self.assertEqual(rec["LastSeenSyncProductVersion"], VER)   # only an older version stamp is raised

    def test_a_home_with_no_library_gets_one_and_the_cookie(self):
        h = self.home("alex", library=False)
        self.run_script()
        self.assertTrue(os.path.isfile(os.path.join(h, ".skipbuddy")))
        self.assertEqual(self.record(h)["LastSeenBuddyBuildVersion"], BUILD)
        self.assertEqual(stat.S_IMODE(os.stat(os.path.join(h, "Library")).st_mode), 0o700)

    def test_NEGATIVE_a_home_below_the_user_id_floor_is_untouched(self):
        h = self.home("daemonlike", {"Keep": 1})
        before = open(os.path.join(h, "Library", "Preferences", NAME), "rb").read()
        r = self.run_script(min_uid=os.getuid() + 1)
        self.assertIn("left alone", r.stdout)
        self.assertIn("written=0", r.stdout)
        self.assertFalse(os.path.exists(os.path.join(h, ".skipbuddy")))
        self.assertEqual(open(os.path.join(h, "Library", "Preferences", NAME), "rb").read(), before)

    def test_NEGATIVE_an_existing_record_from_this_macos_is_kept_byte_for_byte(self):
        h = self.home("alex", {"LastSeenBuddyBuildVersion": BUILD, "DidSeeSiriSetup": False})
        path = os.path.join(h, "Library", "Preferences", NAME)
        before = open(path, "rb").read()
        r = self.run_script()
        self.assertIn("had-record=1", r.stdout)
        self.assertEqual(open(path, "rb").read(), before)
        self.assertFalse(os.path.exists(os.path.join(h, ".skipbuddy")))

    def test_a_27_record_with_another_build_is_also_kept(self):
        h = self.home("alex", {"LastSeenBuddyBuildVersion": "27A1", "LastSeenCloudProductVersion": "27.0"})
        self.run_script()
        self.assertEqual(self.record(h)["LastSeenBuddyBuildVersion"], "27A1")
        self.assertFalse(os.path.exists(os.path.join(h, ".skipbuddy")))

    def test_NEGATIVE_shared_guest_hidden_files_and_links_are_not_homes(self):
        self.home("Shared")
        self.home("Guest")
        os.makedirs(os.path.join(self.data, "Users", ".hidden"))
        real = self.home("real")
        os.symlink(real, os.path.join(self.data, "Users", "link"))
        r = self.run_script()
        self.assertIn("users=1", r.stdout)     # only "real"
        for n in ("Shared", "Guest", ".hidden"):
            self.assertFalse(os.path.exists(os.path.join(self.data, "Users", n, ".skipbuddy")), n)

    def test_running_twice_changes_nothing_the_second_time(self):
        h = self.home("alex")
        self.run_script()
        first = open(os.path.join(h, "Library", "Preferences", NAME), "rb").read()
        r = self.run_script()
        self.assertIn("had-record=1", r.stdout)
        self.assertEqual(open(os.path.join(h, "Library", "Preferences", NAME), "rb").read(), first)

    def test_a_missing_volume_or_version_stops_with_a_message(self):
        r = subprocess.run(["/bin/bash", SCRIPT, os.path.join(self.data, "nope"), VER, BUILD], capture_output=True, text=True)
        self.assertEqual(r.returncode, 2)
        self.assertIn("STOP", r.stdout)
        self.assertEqual(self.run_script(ver="").returncode, 2)

    def test_the_laydown_runs_the_script_and_a_failure_does_not_stop_the_install(self):
        text = open(os.path.join(ROOT, "kit", "laydown", "lay-down-27.sh")).read()
        i = text.index("skip-setup-assistant.sh")
        block = text[i:text.index("\nfi\n", i)]
        self.assertIn('"$DATAMP" "$VERSION" "$BUILD"', block)
        self.assertIn("note ", block)
        self.assertNotIn("stop ", block)


if __name__ == "__main__":
    unittest.main()
