#!/usr/bin/env python3
"""n1_linkdiff.py <objdir with the compiled nouveau .o> <avail list file> [--kernel <file>] [--out <dir>] | --selftest

Which symbols the nouveau objects need that nothing the kext links provides.
  needed   = undefined symbols (nm -u) of every .o in objdir
  provided = symbols the nouveau objects define themselves + the names in <avail list> (one symbol per line, nm spelling with the
             leading underscore) + the optional kernel export list
  missing  = needed - provided, with the files that need each; written to <out>/missing.tsv, summary on stdout.
Both controls must hold or it stops: a planted object needing nmx_planted_undefined_symbol must be reported, and one needing a symbol
taken from the avail list must not be. An empty avail list is an error (it would make everything missing, or nothing)."""
import collections, os, pathlib, re, subprocess, sys, tempfile


BUNDLE_LIB = re.compile(r'^__Z.*\d(IO|OS)[A-Z]')
# names the linker itself makes when it builds a kext: section$start$/section$end$ for a segment's bounds (the SYSINIT linker sets) and _stop /
# _start from the kmod glue (-lkmod). Not defined by any object, so never in the provided set; kmutil accepts them.
LINKER_MADE = re.compile(r'^(section\$(start|end)\$[A-Za-z_]+\$[A-Za-z_0-9.]+|_?_stop|_?_start)$')


def nm(args, path):
    r = subprocess.run(['nm', '-arch', 'x86_64'] + args + [str(path)], capture_output=True, text=True)
    if r.returncode != 0:
        raise SystemExit(f'nm {path}: {r.stderr.strip()}')
    return [l.split()[-1] for l in r.stdout.splitlines() if l.split()]


def diff_objs(objs, avail, kernel=(), allow_empty_avail=False):
    objs = [pathlib.Path(o) for o in objs]
    if not objs:
        raise SystemExit('no objects')
    if not avail and not allow_empty_avail:
        raise SystemExit('the available-symbol list is empty')
    own, need = set(), collections.defaultdict(set)
    for o in objs:
        own.update(nm(['-gU'], o))
        for sym in nm(['-u'], o):
            need[sym].add(o.name)
    # a kernel export list may be written without the Mach-O leading underscore (xnu config/*.exports as converted for the port):
    # match each name both as written and with one underscore added
    kern = set(kernel) | {'_' + k for k in kernel}
    provided = own | set(avail) | kern
    return {s: sorted(f) for s, f in need.items() if s not in provided}, len(objs), len(need), need


def diff(objdir, avail, kernel=()):
    objs = sorted(pathlib.Path(objdir).glob('*.o'))
    if not objs:
        raise SystemExit(f'no .o in {objdir}')
    return diff_objs(objs, avail, kernel)


def selftest():
    d = pathlib.Path(tempfile.mkdtemp(prefix='linkdiff.'))
    def obj(name, src):
        (d / f'{name}.c').write_text(src)
        subprocess.run(['clang', '-arch', 'x86_64', '-c', str(d / f'{name}.c'), '-o', str(d / 'o' / f'{name}.o')], check=True,
                       capture_output=True)
    (d / 'o').mkdir()
    obj('a', 'extern int from_xkpi(void); extern int from_kernel(void); extern int nobody_has_it(void); int in_b(void);\n'
             'int a(void){return from_xkpi()+from_kernel()+nobody_has_it()+in_b();}')
    obj('b', 'int in_b(void){return 1;}')
    miss, n, _, need = diff(d / 'o', ['_from_xkpi'], ['_from_kernel'])
    assert list(miss) == ['_nobody_has_it'] and miss['_nobody_has_it'] == ['a.o'], f'only the unprovided symbol is missing: {miss}'
    print('PASS: a symbol nobody provides is reported with the file that needs it')
    miss3, _, _, _ = diff(d / 'o', ['_from_xkpi'], ['from_kernel'])
    assert '_from_kernel' not in miss3, 'a kernel list written without the leading underscore must still match'
    print('PASS: a kernel export list without the leading underscore matches the Mach-O names')
    assert '_from_xkpi' in need and '_from_kernel' in need and '_from_xkpi' not in miss and '_from_kernel' not in miss and '_in_b' not in miss
    print('PASS: xkpi-provided, kernel-provided and defined-in-another-nouveau-object symbols are not reported')
    miss2, _, _, _ = diff(d / 'o', ['_from_xkpi'])
    assert '_from_kernel' in miss2, 'without the kernel list the kernel symbol is missing (the list is what hides it)'
    print('PASS: the kernel list is what hides kernel symbols')
    try:
        diff(d / 'o', [])
    except SystemExit as e:
        assert 'empty' in str(e)
        print('PASS: an empty available list stops instead of reading as clean or as all-missing')
    miss4, _, _, _ = diff_objs([d / 'o' / 'a.o'], [], ['from_xkpi', 'from_kernel'], allow_empty_avail=True)
    assert sorted(miss4) == ['_in_b', '_nobody_has_it'], f'in list mode a symbol defined by an object NOT on the list is missing: {miss4}'
    miss5, _, _, _ = diff_objs([d / 'o' / 'a.o', d / 'o' / 'b.o'], [], ['from_xkpi', 'from_kernel'], allow_empty_avail=True)
    assert sorted(miss5) == ['_nobody_has_it']
    print('PASS: list mode: a symbol defined by an object that is not on the list is missing, once it is on the list it is not')
    assert BUNDLE_LIB.match('__ZN11IOPCIDevice14extendedConfigEv') and BUNDLE_LIB.match('__ZTV9IOService') and BUNDLE_LIB.match('__ZN8OSObject4freeEv')
    assert not BUNDLE_LIB.match('_linux_rcu_barrier') and not BUNDLE_LIB.match('__ZN5nvkm3fooEv') and not BUNDLE_LIB.match('_nmx_fb_power')
    print('PASS: the IOKit-family pattern matches IOPCIDevice / IOService / OSObject C++ names and not C symbols or other C++ namespaces')
    for ok in ('section$start$__DATA$nmx_sysinit', 'section$end$__DATA$nmx_sysinit', '_stop', '_start'):
        assert LINKER_MADE.match(ok), ok
    for no in ('_linux_rcu_barrier', 'section$start$', '_stopwatch', '_nmx_start_x'):
        assert not LINKER_MADE.match(no), no
    print('PASS: linker-made names (section$start/end, _stop, _start) are recognised; look-alikes are not')
    print('PASS: selftest')


if __name__ == '__main__':
    a = sys.argv[1:]
    if a == ['--selftest']:
        selftest(); sys.exit(0)
    kernel, out = [], None
    if '--kernel' in a:
        i = a.index('--kernel'); kernel = [l.strip() for l in open(a[i + 1]) if l.strip()]; del a[i:i + 2]
    if '--out' in a:
        i = a.index('--out'); out = a[i + 1]; del a[i:i + 2]
    if a and a[0] == '--full':
        # the whole kext link: every object on the list, provided = what those objects define + the kernel exports. Controls: a planted
        # object needing a symbol nobody defines must be reported; one needing a symbol the first listed object defines must be seen
        # and not reported.
        objs = [l.strip() for l in open(a[1]) if l.strip()]
        first = next(sym for sym in nm(['-gU'], objs[0]))
        d = pathlib.Path(tempfile.mkdtemp(prefix='fullctl.'))
        for name, body in (('a', 'extern int nmx_planted_undefined_symbol(void);\nint nmx_ctl_a(void){return nmx_planted_undefined_symbol();}\n'),
                           ('b', f'extern char {first[1:]}[];\nchar *nmx_ctl_b(void){{return {first[1:]};}}\n')):
            (d / f'{name}.c').write_text(body)
            subprocess.run(['clang', '-arch', 'x86_64', '-c', str(d / f'{name}.c'), '-o', str(d / f'nmx_ctl_{name}.o')], check=True,
                           capture_output=True)
        miss, n, nneed, need = diff_objs(objs + [str(d / 'nmx_ctl_a.o'), str(d / 'nmx_ctl_b.o')], [], kernel, allow_empty_avail=True)
        planted = '_nmx_planted_undefined_symbol' in miss
        seen = first in need and first not in miss
        print(f'CONTROL (full link) planted undefined symbol reported: {planted} (want True)   symbol {first} defined in the list, seen and not reported: {seen} (want True)')
        if not planted or not seen:
            print('control failed; stopping.'); sys.exit(3)
        miss.pop('_nmx_planted_undefined_symbol')
        # IOKit family C++ symbols (IOPCIDevice, IOFramebuffer, OS* classes, their vtables and metaclasses) are exported by the kexts named in
        # OSBundleLibraries, whose binaries live only in the boot kernel collection on macOS 26: no file to read them from. They are counted,
        # not listed as missing; kmutil is the authority for them (the kernel-collection test).
        fam = {k: v for k, v in miss.items() if BUNDLE_LIB.match(k)}
        lnk = {k: v for k, v in miss.items() if k not in fam and LINKER_MADE.match(k.lstrip('_') if k.startswith('_section') else k)}
        real = {k: v for k, v in miss.items() if k not in fam and k not in lnk}
        print(f'full link: {n - 2} objects, {nneed} distinct undefined symbols; resolved by OSBundleLibraries (IOKit family C++ names, by pattern, '
              f'kmutil is authoritative): {len(fam)}; made by the linker (section$start/end, _stop/_start): {len(lnk)}; MISSING: {len(real)}')
        for sym, fs in sorted(real.items(), key=lambda kv: (-len(kv[1]), kv[0]))[:60]:
            print(f'{len(fs):4d}  {sym}   {",".join(fs[:3])}')
        sys.exit(0 if not real else 1)
    objdir, availf = a[0], a[1]
    avail = [l.strip() for l in open(availf) if l.strip()]
    miss, n, nneed, need = diff(objdir, avail, kernel)
    planted = '_nmx_planted_undefined_symbol' in miss
    known = avail[0]   # the second control object needs this one: it must be SEEN as needed and NOT reported
    seen = known in need and known not in miss
    print(f'CONTROL planted undefined symbol reported: {planted} (want True)   avail symbol {known} seen and not reported: {seen} (want True)')
    if not planted or not seen:
        print('control failed; the census would be blind. stopping.'); sys.exit(3)
    miss.pop('_nmx_planted_undefined_symbol')
    print(f'objects: {n}   distinct undefined symbols: {nneed}   missing: {len(miss)}')
    if out:
        os.makedirs(out, exist_ok=True)
        with open(os.path.join(out, 'missing.tsv'), 'w') as f:
            for s, fs in sorted(miss.items(), key=lambda kv: (-len(kv[1]), kv[0])):
                f.write(f'{s}\t{len(fs)}\t{",".join(fs[:6])}\n')
        print(f'full list: {out}/missing.tsv')
    for s, fs in sorted(miss.items(), key=lambda kv: (-len(kv[1]), kv[0]))[:40]:
        print(f'{len(fs):4d}  {s}   {",".join(fs[:3])}')
