#!/usr/bin/env python3
"""n1_gplcheck.py <nouveau source dir> <source list file> [--allow name,name] | --selftest

The xe rule (all-xe.sh): no file whose SPDX line starts with GPL may be in the build ("a GPL file is left in xe-src" stops it). Same rule
for nouveau: every file on the source list (the sources that are built) and every .h under the nouveau directory is checked; one or more with an SPDX
identifier starting "GPL" (that includes "GPL-2.0 OR MIT": the xe rule is deliberately the conservative reading) refuses the build, exit 1,
naming each. --allow lists basenames let through for one run, printed loudly; nothing is allowed by default.
Control: --selftest plants a GPL-SPDX file (nouveau_ttm.c's own header line) into a copy and requires the refusal, and requires a clean
tree to pass and an --allow to be reported."""
import pathlib, re, sys, tempfile

PAT = re.compile(r'SPDX-License-Identifier:\s*GPL')


def scan(nouveau_dir, listed, allow=()):
    # what can end up in the kext: every source on the list, and every header under the nouveau directory (any of them may be included).
    # A .c that is in the tree but not on the list (nouveau_ttm.c, replaced by port glue) is not built, so it is not checked.
    files = set(pathlib.Path(nouveau_dir).rglob('*.h')) | {pathlib.Path(f) for f in listed}
    bad, allowed = [], []
    for f in sorted(files):
        try:
            head = f.read_text(errors='replace')[:2000]
        except OSError as e:
            raise SystemExit(f'cannot read {f}: {e}')
        if PAT.search(head):
            (allowed if f.name in allow else bad).append(f)
    return bad, allowed, len(files)


def selftest():
    d = pathlib.Path(tempfile.mkdtemp(prefix='gplcheck.'))
    (d / 'ok.c').write_text('// SPDX-License-Identifier: MIT\nint a;\n')
    (d / 'ok2.h').write_text('/* no spdx at all */\n')
    bad, allowed, n = scan(d, [d / 'ok.c'])
    assert not bad and n == 2, f'a clean tree must pass: {bad}'
    print('PASS: a tree with only MIT and unmarked files is accepted')
    (d / 'nouveau_ttm.c').write_text('// SPDX-License-Identifier: GPL-2.0 OR MIT\nint b;\n')
    bad, allowed, n = scan(d, [])
    assert not bad, f'a GPL .c in the tree but off the source list is not built and must not be refused: {bad}'
    print('PASS: a GPL-marked source that is in the tree but not on the source list (nouveau_ttm.c after the port glue replaced it) is accepted')
    bad, allowed, n = scan(d, [d / 'nouveau_ttm.c'])
    assert [f.name for f in bad] == ['nouveau_ttm.c'], f'the planted GPL file must be refused: {bad}'
    print('PASS: nouveau_ttm.c planted back on the source list (GPL-2.0 OR MIT) is refused, dual licence included')
    (d / 'gpl.h').write_text('/* SPDX-License-Identifier: GPL-2.0-only */\n')
    bad, _, _ = scan(d, [])
    assert [f.name for f in bad] == ['gpl.h']
    (d / 'gpl.h').unlink()
    print('PASS: a GPL-marked header anywhere under the directory is refused')
    bad, allowed, n = scan(d, [d / 'nouveau_ttm.c'], allow=('nouveau_ttm.c',))
    assert not bad and [f.name for f in allowed] == ['nouveau_ttm.c']
    print('PASS: --allow lets exactly that basename through and reports it')
    (d / 'other.c').write_text('// SPDX-License-Identifier: GPL-2.0-only\n')
    bad, _, _ = scan(d, [d / 'other.c'], allow=('nouveau_ttm.c',))
    assert [f.name for f in bad] == ['other.c']
    print('PASS: an allowance does not cover any other GPL file')
    print('PASS: selftest')


if __name__ == '__main__':
    a = sys.argv[1:]
    if a == ['--selftest']:
        selftest(); sys.exit(0)
    allow = ()
    if '--allow' in a:
        i = a.index('--allow'); allow = tuple(x for x in a[i + 1].split(',') if x); del a[i:i + 2]
    listed = [l.strip() for l in open(a[1]) if l.strip()]
    bad, allowed, n = scan(a[0], listed, allow)
    for f in allowed:
        print(f'WARNING: GPL-SPDX file let through by --allow: {f}')
    if bad:
        for f in bad:
            print(f'GPL file left in the build: {f}')
        print(f'refusing: {len(bad)} of {n} files carry a GPL SPDX identifier (a port-own replacement is needed, or --allow for one run)')
        sys.exit(1)
    print(f'GPL check: {n} files, none with a GPL SPDX identifier' + (f' ({len(allowed)} allowed)' if allowed else ''))
