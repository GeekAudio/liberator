#!/usr/bin/env python3
"""RNV-N5 first offline step: does upstream NVK's nouveau kernel backend (src/nouveau/vulkan/nvkmd/nouveau/*.c) compile inside
the tree build_nvk.sh produces?

usage: n5-census.py <mesa source dir after build_nvk.sh, the one holding build/compile_commands.json>
Reads only; compiles with -fsyntax-only into nothing. Takes the compile line meson recorded for nvkmd/nvrm/nvkmd_nvrm_pdev.c,
swaps the source for each nouveau backend file, and adds -fsyntax-only. Prints one line per file and a verdict:
  ABSENT   the file is not in the tree (nvk-macos.patch removed the backend): the answer is "restore it first"
  OK       syntax-only compile passed
  ERRORS n first lines of the error (missing include = libdrm or uapi header the macOS build lacks)
Controls, both must hold or the run is void: (1) the nvrm file itself compiles OK; (2) a planted file with an undeclared
identifier gets ERRORS. Needs the host's clang (run on the mini)."""
import json
import os
import shlex
import subprocess
import sys
import tempfile

BACKEND = "src/nouveau/vulkan/nvkmd/nouveau"
FILES = ("nvkmd_nouveau.h", "nvkmd_nouveau_ctx.c", "nvkmd_nouveau_dev.c", "nvkmd_nouveau_mem.c", "nvkmd_nouveau_pdev.c",
         "nvkmd_nouveau_va.c")
CONTROL = "src/nouveau/vulkan/nvkmd/nvrm/nvkmd_nvrm_pdev.c"


def load(src):
    path = os.path.join(src, "build", "compile_commands.json")
    if not os.path.isfile(path):
        sys.exit("no %s: run build_nvk.sh first" % path)
    with open(path) as fh:
        return json.load(fh)


def find(entries, suffix):
    for e in entries:
        if e["file"].endswith(suffix):
            return e
    return None


def args_for(entry, source):
    argv = shlex.split(entry["command"]) if "command" in entry else list(entry["arguments"])
    out, skip = [], False
    for a in argv:
        if skip:
            skip = False
            continue
        if a in ("-o", "-MF", "-MQ", "-MT"):
            skip = True
            continue
        if a in ("-c", "-MD", entry["file"]) or a.endswith(os.path.basename(entry["file"])):
            continue
        out.append(a)
    return out + ["-fsyntax-only", "-x", "c", source]


def run(entry, source):
    r = subprocess.run(args_for(entry, source), cwd=entry["directory"], capture_output=True, text=True, timeout=120)
    return r.returncode, (r.stderr or "").strip().splitlines()


def main(src):
    entries = load(src)
    ctl = find(entries, CONTROL)
    if ctl is None:
        sys.exit("control compile line not found: %s (is this the nouveau build?)" % CONTROL)
    rc, err = run(ctl, os.path.join(src, CONTROL))
    if rc != 0:
        sys.exit("VOID: control (the nvrm file) does not compile syntax-only: " + " | ".join(err[:3]))
    with tempfile.TemporaryDirectory() as d:
        bad = os.path.join(d, "planted.c")
        with open(bad, "w") as fh:
            fh.write("int f(void) { return undeclared_identifier_n5; }\n")
        rc, _ = run(ctl, bad)
        if rc == 0:
            sys.exit("VOID: the planted file compiled; the check cannot fail")
    absent = clean = failed = 0
    for f in FILES:
        path = os.path.join(src, BACKEND, f)
        if not os.path.isfile(path):
            print("ABSENT  ", f)
            absent += 1
            continue
        if f.endswith(".h"):
            print("PRESENT ", f, "(header, compiled through its users)")
            continue
        rc, err = run(ctl, path)
        if rc == 0:
            print("OK      ", f)
            clean += 1
        else:
            print("ERRORS  ", f, " | ".join(err[:2])[:300])
            failed += 1
    print("verdict: %d absent, %d ok, %d with errors (controls held)" % (absent, clean, failed))


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else sys.exit(__doc__))
