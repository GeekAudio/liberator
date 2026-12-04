#!/usr/bin/env python3
"""asoc-todo.py <missing.tsv> <linux tree> <out.md> [--group PREFIX] [--also name,name] | --selftest

Turns the link census's missing list (link-out/missing.tsv: name, group, number of objects, objects) into the concrete ASoC-lite TODO list:
for every missing symbol in the groups starting with PREFIX (default 'ASoC'): the SOF files that call it and a few call sites, the Linux
definition (file:line, kernel-doc summary line when there is one) and the prototype from include/. Written once per run; nothing is guessed:
a symbol with no definition found in the tree says so."""
import pathlib, re, subprocess, sys, tempfile


def grep(root, pattern, globs, maxn=400):
    r = subprocess.run(['grep', '-rnE', '--include=' + globs[0]] + [f'--include={g}' for g in globs[1:]] + [pattern, str(root)],
                       capture_output=True, text=True)
    return r.stdout.splitlines()[:maxn]


def body_lines(path, line):
    """Lines from the definition line to its closing brace in column 0 (a function body); None when there is no body."""
    lines = pathlib.Path(path).read_text(errors='replace').split('\n')
    i = int(line) - 1
    for j in range(i, min(i + 12, len(lines))):
        if lines[j].startswith('{'):
            for k in range(j, min(j + 3000, len(lines))):
                if lines[k].startswith('}'):
                    return k - i + 1
            return None
        if lines[j].rstrip().endswith(';'):
            return None
    return None


def effort(kind, n):
    """S/M/L from the size of the Linux body. A guide, not a promise: the body calls into the rest of the subsystem, which is what actually costs."""
    if kind in ('data', 'macro'):
        return 'S'
    if n is None:
        return 'M'
    return 'S' if n <= 15 else 'M' if n <= 60 else 'L'


def definition(lx, name):
    """(file:line, summary, prototype, kind, body lines) from the Linux tree; kind is 'function', 'data' or None."""
    dpat = rf'^(static )?(const )?struct [a-z_0-9]+ {re.escape(name)}\[\]'
    for root in ('sound', 'drivers/base', 'fs/debugfs'):
        d = pathlib.Path(lx) / root
        if d.is_dir():
            for line in grep(d, dpat, ['*.c']):
                f, n, txt = line.split(':', 2)
                return f'{pathlib.Path(f).relative_to(lx)}:{n}', 'a data table the SOF code links against (file is compiled as is)', txt.strip(), 'data', None
    pat = rf'^[a-z_][A-Za-z0-9_ \*]*\b{re.escape(name)}\('
    roots = ('sound', 'drivers/base', 'fs/debugfs', 'include/sound', 'include/linux', 'lib')
    for root in roots:                      # real definitions (.c) first, everywhere
        d = pathlib.Path(lx) / root
        if not d.is_dir():
            continue
        for line in grep(d, pat, ['*.c']):
            f, n, _ = line.split(':', 2)
            lines = pathlib.Path(f).read_text(errors='replace').split('\n')
            i = int(n) - 1
            summ = None
            j = i - 1
            while j >= 0 and not lines[j].lstrip().startswith(('/**', '/*')) and lines[j].strip() != '':
                j -= 1
            if j >= 0 and lines[j].lstrip().startswith('/**'):
                for k in range(j, i):
                    m = re.match(rf'\s*\*\s*{re.escape(name)}\s+-\s+(.*)', lines[k])
                    if m:
                        summ = m.group(1).strip()
                        break
            return f'{pathlib.Path(f).relative_to(lx)}:{n}', summ, _.strip(), 'function', body_lines(f, n)
    for root in roots:                      # then a macro or an inline in a header
        d = pathlib.Path(lx) / root
        if not d.is_dir():
            continue
        for line in grep(d, rf'^\s*#\s*define\s+{re.escape(name)}\b', ['*.h']):
            f, n, txt = line.split(':', 2)
            return f'{pathlib.Path(f).relative_to(lx)}:{n}', 'a macro in a header (no body to port; map it to what it expands to)', txt.strip(), 'macro', None
        for line in grep(d, rf'^static inline .*\b{re.escape(name)}\(', ['*.h']):
            f, n, txt = line.split(':', 2)
            return f'{pathlib.Path(f).relative_to(lx)}:{n}', 'a static inline in a header (the body is in the header; the overlay needs the header, not new code)', txt.strip(), 'macro', None
        for line in grep(d, rf'\b{re.escape(name)}\(.*;\s*$', ['*.h']):
            f, n, txt = line.split(':', 2)
            if not txt.lstrip().startswith(('return', 'if', '=', '*', '/')):
                return f'{pathlib.Path(f).relative_to(lx)}:{n}', None, txt.strip(), 'declaration only (definition is in another file)', None
    return None, None, None, None, None


ARTEFACTS = {   # not Linux functions: what the compile line or the compiler adds
    '__stack_chk_fail': 'compiler stack protector, not Linux code: the census compile line has it on and Linux kernel builds do not here; build with -fno-stack-protector (or provide the guard and the fail hook)',
    '__stack_chk_guard': 'same stack protector as __stack_chk_fail',
    '__bzero': 'clang lowers memset(p, 0, n) to __bzero on Darwin; provide it as a one-line memset wrapper, or build with -fno-builtin-memset',
}


def entry(name, files, lx, sof):
    sites = grep(sof, rf'\b{re.escape(name)}\b', ['*.c', '*.h'], 60)
    sites = [x for x in sites if '/* ' not in x.split(':', 2)[2][:3]][:3]
    d, summ, proto, kind, n = definition(lx, name)
    e = 'S' if name in ARTEFACTS else effort(kind, n)
    out = [f'## {name}  [{e}]', f'- callers (objects): {", ".join(f.replace("sound_soc_sof_", "").replace(".o", "") for f in files[:6])}{" ..." if len(files) > 6 else ""}']
    for x in sites:
        f, ln, t = x.split(':', 2)
        out.append(f'  - {pathlib.Path(f).relative_to(lx)}:{ln}: `{t.strip()[:110]}`')
    if name in ARTEFACTS:
        out.append(f'- not a Linux function: {ARTEFACTS[name]}')
    else:
        out.append(f'- Linux definition ({kind or "?"}): {d or "NOT FOUND in this tree (look in include/ macros or another subsystem)"}' + (f', body {n} lines' if n else ''))
        if proto:
            out.append(f'- prototype: `{proto[:150]}`')
        out.append(f'- what it must do: {summ or "(no kernel-doc summary; read the definition above)"}')
    out.append('')
    return e, n, out, kind


def build(tsv, lx, group='ASoC', also=()):
    allrows = [l.rstrip('\n').split('\t') for l in open(tsv) if l.strip()]
    main = sorted((r for r in allrows if r[1].startswith(group) or r[0] in also), key=lambda r: r[0])
    rest = sorted((r for r in allrows if r not in main), key=lambda r: r[0])
    sof = pathlib.Path(lx) / 'sound/soc/sof'
    sizes = {'S': 0, 'M': 0, 'L': 0}; lines = 0; kinds = {'function': 0, 'data': 0}
    body = []
    for r in main:
        e, n, o, kind = entry(r[0], r[3].split(','), lx, sof)
        sizes[e] += 1; lines += n or 0
        kinds['data' if kind == 'data' else 'function'] += 1
        body += o
    out2 = []; sizes2 = {'S': 0, 'M': 0, 'L': 0}
    for r in rest:
        e, n, o, kind = entry(r[0], r[3].split(','), lx, sof)
        sizes2[e] += 1; out2 += o
    hdr = [f'# ASoC-lite TODO: {len(main)} ASoC symbols + {len(rest)} other symbols the SOF sources need that nothing provides', '',
           'Generated by tools/census/asoc-todo.py from the link census (link-out/missing.tsv) and the Linux tree it was run against. Nothing here is implemented.',
           'Effort tag [S/M/L] comes from the size of the Linux body: S up to 15 lines (or a data table that only has to be compiled), M up to 60, L above.',
           'It is a guide to size, not a schedule: a short Linux body often calls deep into the ASoC core structures, which is the real cost.', '',
           '## Totals', f'- section 1 (ASoC): {len(main)} symbols = {kinds["function"]} functions + {kinds["data"]} data tables; effort S {sizes["S"]}, M {sizes["M"]}, L {sizes["L"]}; Linux body lines summed over the functions: {lines}',
           f'- section 2 (other): {len(rest)} symbols; effort S {sizes2["S"]}, M {sizes2["M"]}, L {sizes2["L"]}', '',
           '# Section 1: ASoC core / PCM / control / DAPM / topology', ''] 
    return '\n'.join(hdr + body + ['# Section 2: everything else (platform, debugfs, compiler and libc artefacts)', ''] + out2)


def selftest():
    d = pathlib.Path(tempfile.mkdtemp(prefix='asoctodo.'))
    (d / 'sound/soc').mkdir(parents=True); (d / 'sound/soc/sof').mkdir()
    (d / 'sound/soc/soc-x.c').write_text('/**\n * snd_soc_demo - demo thing\n * @a: x\n */\nint snd_soc_demo(int a)\n{\n\treturn a;\n}\n')
    (d / 'sound/soc/sof/use.c').write_text('int f(void)\n{\n\treturn snd_soc_demo(1);\n}\n')
    t = d / 'm.tsv'
    t.write_text('snd_soc_demo\tASoC core\t1\tsound_soc_sof_use.o\nsnd_soc_gone\tASoC core\t1\tsound_soc_sof_use.o\nregmap_x\tregmap\t1\ta.o\n')
    md = build(t, d)
    assert '## snd_soc_demo  [S]' in md and 'sound/soc/soc-x.c:5' in md and 'demo thing' in md and 'use.c:3' in md and 'body 4 lines' in md
    print('PASS: a missing function gets its callers, its Linux definition and its kernel-doc summary')
    assert 'NOT FOUND' in md.split('## snd_soc_gone')[1] and '## regmap_x' in md.split('# Section 2')[1] and '## regmap_x' not in md.split('# Section 2')[0]
    print('PASS: a function with no definition says so; other groups are not listed')
    print('PASS: selftest')


if __name__ == '__main__':
    a = sys.argv[1:]
    if a == ['--selftest']:
        selftest(); sys.exit(0)
    g = 'ASoC'
    if '--group' in a:
        i = a.index('--group'); g = a[i + 1]; del a[i:i + 2]
    also = ()
    if '--also' in a:
        i = a.index('--also'); also = tuple(a[i + 1].split(',')); del a[i:i + 2]
    if len(a) != 3:
        raise SystemExit(__doc__)
    pathlib.Path(a[2]).write_text(build(a[0], a[1], g, also))
    print(f'wrote {a[2]}')
