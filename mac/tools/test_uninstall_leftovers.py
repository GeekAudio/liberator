#!/usr/bin/env python3
"""A finished removal leaves none of the state the installer and its start-up jobs write, and keeps what must stay.

Runs the real mac/Resources/nullmoth-uninstall.sh against a temporary root (its /Library paths rewritten) with stand-in
id, csrutil, sw_vers, launchctl, ditto and nvram. The install side is read from the driver checkout's package/install.sh
when it is there: every /Library/NullMoth file name it writes must be removed, or be on the keep list below."""
import os
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
SCRIPT = ROOT / 'Resources/nullmoth-uninstall.sh'
V = '7C436110-AB2A-4BBB-A880-FE41995C9F82'
GONE = ['os-major', 'driver-restored', 'bootguard.log', 'lastgood.log', 'driver-version', 'update-pending',
        'lastgood.sh', 'bootguard.sh', 'backlight.sh', 'backlight.level', 'backlight.log']
KEEP = ['backup-20260101-000000.AAAAAA/marker', 'gpu-userland/vulkan.dylib']


class UninstallLeftovers(unittest.TestCase):
    def run_script(self):
        t = pathlib.Path(tempfile.mkdtemp(prefix='unin-'))
        root = t / 'root'
        nm = root / 'Library/NullMoth'
        for d in ('Library/Extensions/NVRM.kext', 'Library/GPUBundles/NVMTLDriver.bundle', 'Library/LaunchDaemons',
                  'Library/KernelCollections', 'Users/Shared'):
            (root / d).mkdir(parents=True)
        nm.mkdir(parents=True)
        for n in GONE:
            (nm / n).write_text('x')
        for n in KEEP:
            (nm / n).parent.mkdir(parents=True, exist_ok=True)
            (nm / n).write_text('x')
        b = t / 'bin'
        b.mkdir()
        for name, body in (('id', 'echo 0'), ('csrutil', 'echo "System Integrity Protection status: disabled."'),
                           ('sw_vers', 'echo 25G999'), ('launchctl', 'exit 0'),
                           ('ditto', 'cp -R "$1" "$2"'), ('nvram', 'echo "nvram $*" >> "$CALLS"; exit 0')):
            (b / name).write_text(f'#!/bin/bash\n{body}\n')
            (b / name).chmod(0o755)
        text = SCRIPT.read_text().replace('PATH=/usr/bin:/bin:/usr/sbin:/sbin; export PATH', '')
        text = re.sub(r'(?<![A-Za-z])/Library/', str(root) + '/Library/', text)
        text = text.replace('/Users/Shared/', str(root) + '/Users/Shared/')
        (t / 'run.sh').write_text(text)
        env = dict(os.environ, PATH=f'{b}:/usr/bin:/bin:/usr/sbin:/sbin', CALLS=str(t / 'calls'))
        r = subprocess.run(['/bin/bash', str(t / 'run.sh')], capture_output=True, text=True, env=env, timeout=60)
        calls = (t / 'calls').read_text() if (t / 'calls').exists() else ''
        return r, nm, calls

    def test_the_installers_state_is_gone_and_the_backups_stay(self):
        r, nm, calls = self.run_script()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        for n in GONE:
            self.assertFalse((nm / n).exists(), n + ' was left behind')
        for n in KEEP:
            self.assertTrue((nm / n).exists(), n + ' must be kept')
        self.assertIn(f'nvram -d {V}:nullmoth-ws-loop', calls)

    def test_every_file_the_installer_names_is_removed_or_kept_on_purpose(self):
        cands = [pathlib.Path(os.environ['NULLMOTH_DRIVER']) / 'package/install.sh'] if os.environ.get('NULLMOTH_DRIVER') else []
        for cand in cands + [ROOT.parents[1] / 'driver' / 'package/install.sh']:
            if cand.is_file():
                inst = cand.read_text()
                break
        else:
            self.skipTest('no driver checkout with package/install.sh next to this repository')
        # what the installer writes on the Mac: code lines only (a comment names folders in prose), not the package's own
        # copy under $HERE/..., and a name never ends in the full stop of a sentence
        code = "\n".join(l for l in inst.splitlines() if not l.lstrip().startswith("#"))
        named = {n.rstrip(".") for n in re.findall(r'(?<!\$HERE)(?<!\$P)/Library/NullMoth/([A-Za-z0-9_.-]+)', code)}
        script = SCRIPT.read_text()
        keep_on_purpose = {'backup-', 'gpu-userland', 'install.lock', 'driver-version.tmp', 'kexts', 'nvfw', 'licenses'}
        missing = sorted(n for n in named if n not in script and n not in keep_on_purpose)
        self.assertEqual(missing, [], 'named by the installer, never removed')


if __name__ == '__main__':
    unittest.main()
