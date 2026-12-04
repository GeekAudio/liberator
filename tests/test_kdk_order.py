"""make-kernel-collections.sh takes Apple's Kernel Debug Kit first: --kdk, then the kit Apple's installer put in
/Library/Developer/KDKs, then an image already downloaded, and only then the third party's copy, with a printed note on
how to get Apple's. The step that chooses runs here in bash with the folder moved to a temporary one."""
import os
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCRIPT = os.path.join(HERE, "kit", "laydown", "make-kernel-collections.sh")
BUILD = "26B123"


def block():
    with open(SCRIPT) as fh:
        text = fh.read()
    start = text.index('step "the Kernel Debug Kit"')
    return text[start:text.index("WP=$WORK;", start)]


def run(kdk_arg="", installed=None, cached=False, offer="1251288981"):
    t = tempfile.mkdtemp(prefix="kdkorder-")
    kdks, work = os.path.join(t, "KDKs"), os.path.join(t, "work")
    os.makedirs(kdks)
    os.makedirs(work)
    if installed:
        k = os.path.join(kdks, installed, "System", "Library", "Kernels")
        os.makedirs(k)
        open(os.path.join(k, "kernel"), "w").close()
    if cached:
        with open(os.path.join(work, f"Kernel_Debug_Kit_27.2_build_{BUILD}.dmg"), "wb") as fh:
            fh.truncate(1251288981)
    harness = f'''
BUILD={BUILD}; KDK_SIZE=1251288981; KDK_URL=https://third-party.invalid/kit.dmg
NEED_GB_DOWNLOAD=8; NEED_GB_IMAGE=7; NEED_GB_FOLDER=1
KDK_DIR="{kdks}"; WORK="{work}"; KDK="{kdk_arg}"
step() {{ echo "STEP $*"; }}; ok() {{ echo "OK $*"; }}; note() {{ echo "NOTE $*"; }}
stop() {{ echo "STOP $*"; exit 1; }}
curl() {{ echo "content-length: {offer}"; }}
{block()}
echo "KIND=$SRC_KIND KDK=$KDK"
'''
    out = subprocess.run(["/bin/bash", "-c", harness], capture_output=True, text=True)
    return out.stdout, kdks


class Order(unittest.TestCase):
    def test_an_installed_apple_kit_is_used_and_nothing_is_downloaded(self):
        out, kdks = run(installed=f"KDK_27.2_{BUILD}.kdk")
        self.assertIn("KIND=folder", out)
        self.assertIn(os.path.join(kdks, f"KDK_27.2_{BUILD}.kdk"), out)
        self.assertIn("Apple's Kernel Debug Kit installed", out)
        self.assertNotIn("third-party.invalid", out)

    def test_an_installed_kit_of_another_version_name_for_the_same_build_is_found(self):
        out, _ = run(installed=f"KDK_27.2.1_{BUILD}.kdk")
        self.assertIn("KIND=folder", out)

    def test_apples_kit_wins_over_an_image_downloaded_earlier(self):
        out, _ = run(installed=f"KDK_27.2_{BUILD}.kdk", cached=True)
        self.assertIn("KIND=folder", out)

    def test_an_explicit_kdk_wins_over_the_installed_kit(self):
        t = tempfile.mkdtemp()
        os.makedirs(os.path.join(t, "System", "Library", "Kernels"))
        open(os.path.join(t, "System", "Library", "Kernels", "kernel"), "w").close()
        out, _ = run(kdk_arg=t, installed=f"KDK_27.2_{BUILD}.kdk")
        self.assertIn(f"KDK={t}", out)
        self.assertIn("using " + t, out)

    def test_with_no_apple_kit_the_third_party_copy_is_used_and_the_note_says_so_and_how_to_get_apples(self):
        out, _ = run()
        self.assertIn("KIND=download", out)
        self.assertIn("a third party's copy of Apple's file", out)
        self.assertIn("third-party.invalid", out)
        self.assertIn("developer.apple.com/download/all", out)
        self.assertIn("--kdk", out)

    def test_a_cached_download_is_still_used_when_there_is_no_apple_kit(self):
        out, _ = run(cached=True)
        self.assertIn("found ", out)
        self.assertNotIn("a third party's copy", out)

    def test_a_folder_that_is_not_a_kit_is_not_taken_for_one(self):
        t = tempfile.mkdtemp()
        out, _ = run(kdk_arg=t)
        self.assertIn("STOP --kdk", out)

    def test_the_kit_for_another_build_is_not_taken(self):
        out, _ = run(installed="KDK_27.2_26B999.kdk")
        self.assertIn("KIND=download", out)


if __name__ == "__main__":
    unittest.main()
