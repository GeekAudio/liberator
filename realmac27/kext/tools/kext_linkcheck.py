#!/usr/bin/env python3
"""kext_linkcheck.py - every symbol a kext imports must be exported by a library its Info.plist declares.

A kext whose imports do not resolve is refused at load; for the platform expert that means the machine cannot boot
and no panic is written. Run before ANY boot-path kext reaches a machine.
usage: kext_linkcheck.py <kext binary> <Info.plist> <KDK System/Library dir>   exit 0 = all resolve, 1 = missing
"""
import os, plistlib, subprocess, sys

def exports(path):
    # A KPI symbol set (System.kext/PlugIns/*.kext) lists what it exports as undefined entries the kernel resolves;
    # a real family kext exports what it defines.
    symset = '/System.kext/PlugIns/' in path
    out = subprocess.run(['nm', '-g', '-arch', 'x86_64', path], capture_output=True, text=True).stdout
    syms = set()
    for line in out.splitlines():
        f = line.split()
        if len(f) >= 2 and (symset or f[-2] != 'U'): syms.add(f[-1])
    return syms

def main():
    binary, info, lib = sys.argv[1:4]
    want = plistlib.load(open(info, 'rb')).get('OSBundleLibraries', {})
    kexts = {}   # bundle id -> executable, for every kext in the KDK (plug-ins included)
    for root, dirs, files in os.walk(os.path.join(lib, 'Extensions')):
        if root.endswith('.kext') and os.path.exists(os.path.join(root, 'Info.plist')) or \
           os.path.exists(os.path.join(root, 'Contents', 'Info.plist')) and root.endswith('.kext'):
            ip = os.path.join(root, 'Contents', 'Info.plist')
            if not os.path.exists(ip): ip = os.path.join(root, 'Info.plist')
            try: d = plistlib.load(open(ip, 'rb'))
            except Exception: continue
            ex = d.get('CFBundleExecutable')
            for cand in (os.path.join(root, 'Contents', 'MacOS', ex or ''), os.path.join(root, ex or '')):
                if ex and os.path.isfile(cand): kexts[d.get('CFBundleIdentifier')] = cand
    have, missing_libs = set(), []
    for bid in want:
        if bid in kexts: have |= exports(kexts[bid])
        else: missing_libs.append(bid)
    und = [l.split()[-1] for l in subprocess.run(['nm', '-u', binary], capture_output=True, text=True).stdout.splitlines() if l.strip()]
    bad = [s for s in und if s not in have]
    print(f'{len(und)} imports, {len(want)} libraries ({len(have)} exports)' + (f', libraries not found: {missing_libs}' if missing_libs else ''))
    for s in bad: print('  UNRESOLVED', s)
    print('LINK OK' if not bad and not missing_libs else f'LINK FAIL: {len(bad)} unresolved')
    return 0 if not bad and not missing_libs else 1

sys.exit(main())
