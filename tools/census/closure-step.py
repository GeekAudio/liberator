#!/usr/bin/env python3
"""closure-step.py <missing.tsv> <linux tree> <done.txt> <out sources.txt> <out report.txt> | --selftest

One step of the transitive ASoC estimate. For every symbol the link census reports missing, find the Linux file that defines it (asoc-todo's
definition search). A definition under sound/ in a .c file not compiled yet goes to <out sources.txt> (absolute paths, one per line): those are the
ASoC/ALSA stack files the next round compiles. Everything else is listed in <out report.txt> with why: defined outside sound/ (kernel
infrastructure the port provides another way: fs/, drivers/, lib/), defined in a header (macro or inline), or no definition found (compiler/libc
artefact, FreeBSD side). A file already in <done.txt> is not compiled twice (its own missing symbols are reported by its link diff)."""
import importlib.util, pathlib, sys, tempfile

HERE = pathlib.Path(__file__).resolve().parent


def load_todo():
    spec = importlib.util.spec_from_file_location('asoc_todo', HERE / 'asoc-todo.py')
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def step(tsv, lx, done, todo=None):
    todo = todo or load_todo()
    lx = pathlib.Path(lx)
    done = set(done)
    new, rep = {}, []
    for line in open(tsv):
        if not line.strip():
            continue
        name = line.split('\t')[0]
        d, _s, _p, kind, _n = todo.definition(str(lx), name)
        if d is None:
            rep.append(f'{name}\tno definition in the tree (compiler, libc or FreeBSD-side symbol)')
            continue
        f = d.rsplit(':', 1)[0]
        if kind in ('macro',) or not f.endswith('.c'):
            rep.append(f'{name}\tdefined in a header ({f}): macro or inline, needs the header, not a source file')
        elif not f.startswith('sound/'):
            rep.append(f'{name}\tdefined outside sound/ ({f}): kernel infrastructure, provided by the port another way')
        elif str(lx / f) in done:
            rep.append(f'{name}\tdefined in {f}, already compiled: left for its link diff')
        else:
            new.setdefault(str(lx / f), []).append(name)
    return new, rep


def selftest():
    d = pathlib.Path(tempfile.mkdtemp(prefix='clstep.'))
    (d / 'sound/soc').mkdir(parents=True); (d / 'fs/debugfs').mkdir(parents=True)
    (d / 'sound/soc/a.c').write_text('int snd_a(void)\n{\n\treturn 1;\n}\n')
    (d / 'sound/soc/b.c').write_text('int snd_b(void)\n{\n\treturn 2;\n}\n')
    (d / 'fs/debugfs/f.c').write_text('void debugfs_x(void)\n{\n}\n')
    t = d / 'm.tsv'
    t.write_text('snd_a\tg\t1\tx.o\nsnd_b\tg\t1\tx.o\ndebugfs_x\tg\t1\tx.o\nnope\tg\t1\tx.o\n')
    new, rep = step(t, d, [str(d / 'sound/soc/b.c')])
    assert list(new) == [str(d / 'sound/soc/a.c')], new
    txt = '\n'.join(rep)
    assert 'already compiled' in txt and 'outside sound/' in txt and 'no definition' in txt, txt
    print('PASS: new sound/ sources are chosen; compiled ones, non-sound files and unknown symbols are reported, not chosen')
    print('PASS: selftest')


if __name__ == '__main__':
    a = sys.argv[1:]
    if a == ['--selftest']:
        selftest(); sys.exit(0)
    if len(a) != 5:
        raise SystemExit(__doc__)
    done = [l.strip() for l in open(a[2]) if l.strip()] if pathlib.Path(a[2]).exists() else []
    new, rep = step(a[0], a[1], done)
    pathlib.Path(a[3]).write_text(''.join(f + '\n' for f in sorted(new)))
    pathlib.Path(a[4]).write_text('\n'.join(rep) + '\n')
    print(f'{len(new)} new source file(s) from {sum(len(v) for v in new.values())} missing symbol(s); {len(rep)} symbol(s) not resolved by a source file')
