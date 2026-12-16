#!/usr/bin/env python3
"""fork_nouveau.py <scratch linux-6.14 tree>: the source edits the nouveau port needs that a shim header cannot make. Idempotent.

Anchored on exact text with asserted counts, written with os.replace. Refuses a tree under build/gpu-src (the shared full tree) and
any symlink: run it on a scratch copy only.
  nouveau_drm.c   fdinfo name: pid_nr(rcu_dereference(fpriv->pid)) -> fpriv->pid. xkpi's drm_file.pid is a pid_t, Linux's is a struct pid *."""
import os, sys, pathlib

tree = pathlib.Path(sys.argv[1]).resolve()
if 'build/gpu-src' in str(tree):
    sys.exit(f'{tree}: the shared tree; run on a scratch copy')
N = tree / 'drivers/gpu/drm/nouveau'


def edit(rel, old, new):
    p = N / rel
    if p.is_symlink() or not p.is_file():
        sys.exit(f'{p}: not a regular file; refusing')
    s = p.read_text()
    if new in s and old not in s:
        print('already', rel); return
    if s.count(old) != 1:
        sys.exit(f'{rel}: anchor found {s.count(old)} times (want 1): {old!r}')
    tmp = p.with_name(p.name + '.new'); tmp.write_text(s.replace(old, new)); os.replace(tmp, p)
    print('patched', rel)


edit('nouveau_drm.c', 'current->comm, pid_nr(rcu_dereference(fpriv->pid)));', 'current->comm, (int)fpriv->pid); /* nmx: xkpi drm_file.pid is a pid_t */')
