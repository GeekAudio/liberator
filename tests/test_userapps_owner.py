"""kit/system/libexec/a2x-userapps.sh runs as root every five minutes and routes the ARM-only apps in /Applications
and in every account's ~/Applications. Root must never write inside a folder an account owns: an account's apps are
routed by that account, and any part from the .app down that is a link, or not the app owner's, is refused.

The script runs here as the test's own account. A2X_ME_UID=0 makes it act as root would, so the test account's apps
count as another account's. Every file-changing command (cp, mv, chown, chmod, mkdir, rm) goes through a stand-in that
records who ran it: "root", or "user:<uid>" inside the account pass (the stand-in for sudo -u sets that tag). The
programs are real thin arm64 Mach-O files cut from /usr/bin/true; mkroute.sh and a2xroute are stand-ins."""
import os
import plistlib
import shutil
import stat
import struct
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCRIPT = os.path.join(ROOT, "kit", "system", "libexec", "a2x-userapps.sh")
REAL = {"cp": "/bin/cp", "mv": "/bin/mv", "chmod": "/bin/chmod", "mkdir": "/bin/mkdir", "rm": "/bin/rm", "chown": "/usr/sbin/chown"}


def arm64_program():
    """The arm64 slice of /usr/bin/true as its own file: what `file` calls arm64 and has no Intel half."""
    with open("/usr/bin/true", "rb") as fh:
        b = fh.read()
    if struct.unpack(">I", b[:4])[0] != 0xCAFEBABE:
        return None
    n = struct.unpack(">I", b[4:8])[0]
    for i in range(n):
        cpu, sub, off, size, align = struct.unpack(">iiIII", b[8 + 20 * i:28 + 20 * i])
        if cpu == 0x0100000C:
            return b[off:off + size]
    return None


ARM = arm64_program()


@unittest.skipUnless(ARM and os.path.exists("/usr/libexec/PlistBuddy"), "needs macOS (/usr/bin/true with an arm64 slice, PlistBuddy)")
class UserAppsOwner(unittest.TestCase):
    def setUp(self):
        self.t = tempfile.mkdtemp()
        self.uid = os.getuid()
        t = self.t
        self.shims, self.adir = os.path.join(t, "shims"), os.path.join(t, "a2x")
        os.makedirs(self.shims); os.makedirs(self.adir)
        self.log = os.path.join(t, "commands.log")
        for name, real in REAL.items():
            self.put(os.path.join(self.shims, name),
                     f'#!/bin/bash\necho "${{A2X_TEST_AS:-root}} {name} in $(pwd -P): $*" >> "$A2X_TEST_LOG"\nexec {real} "$@"\n', 0o755)
        self.put(os.path.join(t, "asuser"), '#!/bin/bash\nu=$1; shift\nA2X_TEST_AS=user:$u exec "$@"\n', 0o755)
        for f in ("a2xhost-mac.unsigned", "a2xhost-cat.unsigned"):
            self.put(os.path.join(self.adir, f), "host\n", 0o755)
        self.put(os.path.join(self.adir, "a2xroute"), "#!/bin/bash\necho 1\n", 0o755)
        self.put(os.path.join(self.adir, "mkroute.sh"), '#!/bin/bash\ncp "$2" "$3" && printf ROUTED >> "$3"\n', 0o755)
        self.users = os.path.join(t, "Users", "someone", "Applications")
        os.makedirs(self.users)
        self.rootlib = os.path.join(t, "rootlib")           # stands in for /Library/NullMoth/libexec
        os.makedirs(self.rootlib)
        self.put(os.path.join(self.rootlib, "a2x-userapps.sh"), ARM, 0o755)

    def tearDown(self):
        shutil.rmtree(self.t, ignore_errors=True)

    @staticmethod
    def put(path, data, mode=0o644):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb" if isinstance(data, bytes) else "w") as fh:
            fh.write(data)
        os.chmod(path, mode)

    def app(self, where, name, exe, program=True):
        a = os.path.join(where, name + ".app")
        os.makedirs(os.path.join(a, "Contents"))
        with open(os.path.join(a, "Contents", "Info.plist"), "wb") as fh:
            plistlib.dump({"CFBundleExecutable": exe}, fh)
        if program:
            self.put(os.path.join(a, "Contents", "MacOS", exe), ARM, 0o755)
        return a

    def run_script(self, *args, me=0, roots=None):
        env = {k: v for k, v in os.environ.items() if not k.startswith("A2X")}
        path = f"{self.shims}:/usr/bin:/bin:/usr/sbin:/sbin"
        env.update({"PATH": path, "A2X_PATH": path, "A2X_TEST_LOG": self.log, "A2X_ASUSER": os.path.join(self.t, "asuser"),
                    "A2X_ME_UID": str(me), "A2X_DIR": self.adir, "A2X_KEEP": os.path.join(self.t, "keep"),
                    "A2X_UKEEP": os.path.join(self.t, "ukeep"), "A2X_LOG": os.path.join(self.t, "userapps.log"),
                    "A2X_APP_ROOTS": roots or self.users})
        return subprocess.run(["/bin/bash", SCRIPT, *args], capture_output=True, text=True, env=env, timeout=120)

    def root_writes_in(self, tree):
        if not os.path.exists(self.log):
            return []
        with open(self.log) as fh:
            return [l.strip() for l in fh if l.startswith("root ") and tree in l]

    def routed(self, path):
        with open(path, "rb") as fh:
            return fh.read().endswith(b"ROUTED")

    def test_the_userapps_script_never_writes_as_root_into_a_user_owned_tree(self):
        good = self.app(self.users, "Good", "Good")
        self.run_script()
        self.assertTrue(self.routed(os.path.join(good, "Contents", "MacOS", "Good")), "the account's app was not routed at all")
        self.assertEqual(self.root_writes_in(os.path.join(self.t, "Users")), [])

    def test_a_linked_Contents_MacOS_is_refused(self):
        a = self.app(self.users, "Linked", "a2x-userapps.sh", program=False)
        os.symlink(self.rootlib, os.path.join(a, "Contents", "MacOS"))
        self.run_script()
        self.assertFalse(self.routed(os.path.join(self.rootlib, "a2x-userapps.sh")), "a file behind the linked Contents/MacOS was replaced")
        self.assertEqual(self.root_writes_in(self.rootlib), [])

    def test_a_CFBundleExecutable_with_dot_dot_is_refused(self):
        victim = os.path.join(self.users, "victim", "v")
        self.put(victim, ARM, 0o755)
        self.app(self.users, "Dots", "../../../victim/v", program=False)
        os.makedirs(os.path.join(self.users, "Dots.app", "Contents", "MacOS"))
        self.run_script()
        self.assertFalse(self.routed(victim), "a program outside the app, named with ../, was replaced")

    def test_a_CFBundleExecutable_of_dot_dot_slash_dot_dot_slash_x_is_refused(self):
        a = self.app(self.users, "Up", "../../x", program=False)
        os.makedirs(os.path.join(a, "Contents", "MacOS"))
        x = os.path.join(a, "x")                                # Contents/MacOS/../../x is the app's own folder
        self.put(x, ARM, 0o755)
        self.run_script(me=self.uid)                            # even root's own pass on its own app refuses it
        self.assertFalse(self.routed(x))

    def test_undo_puts_an_accounts_program_back_as_that_account(self):
        good = self.app(self.users, "Good", "Good")
        f = os.path.join(good, "Contents", "MacOS", "Good")
        kept = os.path.join(self.t, "keep") + f                 # an original an older version kept in root's folder
        self.put(kept, ARM, 0o755)
        with open(f, "ab") as fh:
            fh.write(b"ROUTED")
        r = self.run_script("--undo")
        with open(f, "rb") as fh:
            self.assertEqual(fh.read(), ARM, r.stdout + r.stderr)
        self.assertEqual(self.root_writes_in(os.path.join(self.t, "Users")), [])

    def test_a_pass_then_undo_round_trips_through_the_accounts_own_originals(self):
        good = self.app(self.users, "Good", "Good")
        f = os.path.join(good, "Contents", "MacOS", "Good")
        self.run_script()
        self.assertTrue(self.routed(f))
        self.run_script("--undo")
        with open(f, "rb") as fh:
            self.assertEqual(fh.read(), ARM)
        self.assertEqual(self.root_writes_in(os.path.join(self.t, "Users")), [])

    def test_an_account_folder_that_is_a_link_is_skipped(self):
        good = self.app(self.users, "Good", "Good")
        link = os.path.join(self.t, "Users", "other", "Applications")
        os.makedirs(os.path.dirname(link)); os.symlink(self.users, link)
        self.run_script(roots=link)
        self.assertFalse(self.routed(os.path.join(good, "Contents", "MacOS", "Good")))

    def test_control_an_app_the_pass_owns_is_routed_in_place(self):
        # root's own apps: the pass and the app have one owner (here the test account), and root does the work itself
        good = self.app(self.users, "Good", "Good")
        self.run_script(me=self.uid)
        self.assertTrue(self.routed(os.path.join(good, "Contents", "MacOS", "Good")))
        with open(self.log) as fh:
            self.assertFalse(any(l.startswith("user:") for l in fh), "root's own app went to an account pass")
        # positive control for the arms that look for root's writes: here root does write in that tree, from inside it
        self.assertNotEqual(self.root_writes_in(os.path.join(self.t, "Users")), [])

    def test_root_refuses_its_own_app_when_a_part_is_writable_by_others(self):
        good = self.app(self.users, "Good", "Good")
        os.chmod(os.path.join(good, "Contents", "MacOS"), 0o777)
        self.run_script(me=self.uid)
        self.assertFalse(self.routed(os.path.join(good, "Contents", "MacOS", "Good")))


if __name__ == "__main__":
    unittest.main()
