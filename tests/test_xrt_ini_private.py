"""The XRT settings file the log collector hands to xrt-smi is written by the script into its own folder.

The block in mac/Resources/nullmoth-setup.sh used to make the folder as the console user in /tmp and write the file
as that user. These arms run the real block (cut from the script between its two echo lines) with stand-ins for
xrt-smi, the NPU probe and npu_run, and check who owns the folder and file, that it is not in /tmp, that the
script's cleanup removes it, and that a failed mktemp does not stop the section.
"""
import os
import pathlib
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
SCRIPT = ROOT / 'mac/Resources/nullmoth-setup.sh'
START = 'echo; echo "== AMD: xrt-smi examine'
END = 'else echo "(XRT not installed)"; fi'


def block():
    text = SCRIPT.read_text()
    a = text.index(START)
    b = text.index(END, a) + len(END)
    return text[a:b]


class XrtIniPrivate(unittest.TestCase):
    def run_block(self, mktemp_ok=True):
        with tempfile.TemporaryDirectory() as d:
            d = pathlib.Path(d)
            npu = d / 'npu'
            (npu / 'xrt/bin').mkdir(parents=True)
            (npu / 'bin').mkdir()
            smi = npu / 'xrt/bin/xrt-smi'
            # the stand-in reports where the settings file is, who owns it and its mode, and what it says
            smi.write_text('#!/bin/bash\n[ "$XRT_INI_PATH" = /dev/null ] && { echo "INI null"; exit 0; }\n'
                           'echo "INI $XRT_INI_PATH $(stat -f "%u %Lp" "$XRT_INI_PATH") '
                           'DIR $(stat -f "%u %Lp" "$(dirname "$XRT_INI_PATH")")"\n'
                           'grep -q "^verbosity=7$" "$XRT_INI_PATH" && echo CONTENT-OK\n')
            smi.chmod(0o755)
            probe = npu / 'bin/nmx-npu-probe'
            probe.write_text('#!/bin/bash\nexit 0\n')
            probe.chmod(0o755)
            fakebin = d / 'fakebin'
            fakebin.mkdir()
            if not mktemp_ok:
                (fakebin / 'mktemp').write_text('#!/bin/bash\nexit 1\n')
                (fakebin / 'mktemp').chmod(0o755)
            prog = ('set -e\nXRTDIR=\ncleanup() { [ -n "${XRTDIR:-}" ] && rm -rf "$XRTDIR"; true; }\n'
                    'npu_run() { shift; "$@"; }\n'
                    f'NPUDIR={npu}\nnpu_pci=1\nconsole_user=$(id -un)\n'
                    + block() + '\necho "AFTER XRTDIR=[$XRTDIR]"\ncleanup\n')
            env = dict(os.environ, PATH=f'{fakebin}:/usr/bin:/bin')
            r = subprocess.run(['/bin/bash', '-c', prog], capture_output=True, text=True, env=env, timeout=30)
            return r

    def test_the_settings_file_is_owned_by_the_script_and_not_in_tmp(self):
        r = self.run_block()
        self.assertEqual(r.returncode, 0, r.stderr)
        line = next(l for l in r.stdout.splitlines() if l.startswith('INI '))
        _, path, fuid, fmode, _, duid, dmode = line.split()
        self.assertTrue(path.startswith('/var/tmp/nullmoth-xrt.'), path)
        self.assertNotIn('/tmp/nullmoth-xrt', path.replace('/var/tmp/', '/'))
        self.assertEqual(int(fuid), os.getuid(), 'the file must belong to whoever runs the script (root in use)')
        self.assertEqual(int(duid), os.getuid())
        self.assertEqual(fmode, '644', 'readable by xrt-smi, writable only by its owner')
        self.assertEqual(dmode, '755')
        self.assertIn('CONTENT-OK', r.stdout)
        self.assertFalse(os.path.exists(os.path.dirname(path)), 'the folder is removed at the end of the section')
        self.assertIn('AFTER XRTDIR=[]', r.stdout)

    def test_a_failed_mktemp_runs_without_the_log_and_does_not_stop(self):
        r = self.run_block(mktemp_ok=False)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn('INI null', r.stdout)
        self.assertIn('could not make a private folder', r.stdout)

    def test_the_old_user_owned_tmp_folder_is_gone(self):
        b = block()
        self.assertNotIn('sudo -u "$console_user" mktemp', b)
        self.assertNotIn('sudo -u "$console_user" tee', b)
        cleanup = next(l for l in SCRIPT.read_text().split('\n') if l.startswith('cleanup() {'))
        self.assertIn('[ -n "${XRTDIR:-}" ] && rm -rf "$XRTDIR"', cleanup,
                      'the script-wide cleanup removes the folder if the run is interrupted')


if __name__ == '__main__':
    unittest.main()
