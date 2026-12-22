"""An installed v3 kit that is not whole is refused with its own reason, not as "not public".

Users with the kit already installed (setup log: "ok already installed") were stopped with "It needs the NullMoth v3 kit,
which is not public". The kit_ok check in mac/Resources/nullmoth-golden-gate.sh now records what is wrong and
kit_refusal words it; the plain "not offered" text stays for the case where there is no kit at all.
"""
import os
import pathlib
import subprocess
import tempfile
import unittest

SCRIPT = pathlib.Path(os.environ.get("GG_SCRIPT", pathlib.Path(__file__).resolve().parents[1] / "mac/Resources/nullmoth-golden-gate.sh"))
TEXT = SCRIPT.read_text()


def cut(name):
    a = TEXT.index(f"\n{name}() ") + 1
    first = TEXT[a:].split("\n", 1)[0]
    # a one-line function ends in "}" (a trailing comment may follow); a longer one closes on a line of its own
    end = TEXT.index("\n", a) + 1 if "; }" in first else TEXT.index("\n}\n", a) + 3
    return TEXT[a:end]


def line(prefix):
    a = TEXT.index("\n" + prefix) + 1
    return TEXT[a:TEXT.index("\n", a) + 1]


HEAD = "MANIFEST=v3-kit.json\n" + line("NOT_OFFERED=") + cut("pex") + cut("kv") + cut("kit_ok")
REFUSAL = cut("kit_refusal") if "\nkit_refusal() " in TEXT else 'kit_refusal() { printf "%s" "$NOT_OFFERED"; }\n'


def run(kit):
    prog = f'KIT="{kit}"\n{HEAD}{REFUSAL}kit_ok; kit_refusal; echo'
    return subprocess.run(["/bin/bash", "-c", prog], capture_output=True, text=True, timeout=30).stdout


def make(darwin=27, kexts=("A.kext",), boot=("-v",), hold=True):
    d = pathlib.Path(tempfile.mkdtemp())
    manifest = {"darwin": darwin, "kexts": [{"name": k} for k in kexts], "boot_args": list(boot)}
    import plistlib
    (d / "v3-kit.json").write_bytes(plistlib.dumps(manifest, fmt=plistlib.FMT_XML))
    for k in kexts:
        if hold:
            (d / "Kexts" / k / "Contents").mkdir(parents=True)
            (d / "Kexts" / k / "Contents" / "Info.plist").write_text("x")
    return d


class KitRefusal(unittest.TestCase):
    def test_no_kit_at_all_keeps_the_plain_not_offered_text(self):
        self.assertIn("which is not public", run("/nonexistent"))

    def test_an_installed_kit_for_the_wrong_darwin_says_so(self):
        out = run(make(darwin=26))
        self.assertIn("installed but unusable", out)
        self.assertIn("not for macOS 27", out)
        self.assertNotIn("which is not public", out)

    def test_an_installed_kit_missing_a_listed_driver_names_it(self):
        out = run(make(kexts=("Gone.kext",), hold=False))
        self.assertIn("lists Gone.kext but does not hold it", out)
        self.assertNotIn("which is not public", out)

    def test_an_installed_kit_without_verbose_boot_says_so(self):
        self.assertIn("do not include -v", run(make(boot=("-x",))))

    def test_a_whole_kit_is_accepted(self):
        out = run(make())
        self.assertNotIn("unusable", out)


if __name__ == "__main__":
    unittest.main()
