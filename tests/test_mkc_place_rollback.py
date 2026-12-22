"""make-kernel-collections.sh places both collections together or not at all: the place step, cut out of the script and
run with stand-ins for root-only commands, leaves the old collections in place when the second one fails."""
import hashlib
import os
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCRIPT = os.path.join(HERE, "kit", "laydown", "make-kernel-collections.sh")


def place_step():
    text = open(SCRIPT, encoding="utf-8").read()
    start = text.index('step "place"')
    end = text.index("pg collections 100 0 0", start)
    return text[start:end]


def run(new_boot, new_sys, want_sys_sha=None):
    d = tempfile.mkdtemp()
    build, out = os.path.join(d, "build"), os.path.join(d, "out")
    os.makedirs(build); os.makedirs(out)
    for n, body in (("Boot.kc", "old boot"), ("Sys.kc", "old sys")):
        open(os.path.join(out, n), "w").write(body)
    open(os.path.join(build, "Boot.kc"), "w").write(new_boot)
    open(os.path.join(build, "Sys.kc"), "w").write(new_sys)
    sha = lambda s: hashlib.sha256(s.encode()).hexdigest()
    kinds = f"boot 1 x 1 {sha(new_boot)} Boot.kc\nsys 1 x 1 {want_sys_sha or sha(new_sys)} Sys.kc"
    prog = ("set -u\nstep() { :; }\nchown() { :; }\nsha() { shasum -a 256 \"$1\" | cut -d' ' -f1; }\n"
            "stop() { echo \"STOP $*\"; exit 1; }\n"
            f"BUILD_DIR='{build}'; OUT='{out}'\nKINDS='{kinds}'\n" + place_step() + "echo PLACED\n")
    r = subprocess.run(["bash", "-c", prog], capture_output=True, text=True, timeout=30)
    files = {n: open(os.path.join(out, n)).read() for n in sorted(os.listdir(out))}
    return r.stdout, files


class PlaceTogether(unittest.TestCase):
    def test_both_collections_are_placed_and_no_copy_is_left(self):
        out, files = run("new boot", "new sys")
        self.assertIn("PLACED", out)
        self.assertEqual(files, {"Boot.kc": "new boot", "Sys.kc": "new sys"})

    def test_a_second_collection_that_fails_puts_the_first_one_back(self):
        out, files = run("new boot", "new sys", want_sys_sha="0" * 64)
        self.assertIn("are back in place", out)
        self.assertEqual(files, {"Boot.kc": "old boot", "Sys.kc": "old sys"})


if __name__ == "__main__":
    unittest.main()
