#!/usr/bin/env python3
"""Finds variables a shell script reads without a default and never assigns: what `set -u` would abort on.
An approximation of shellcheck SC2154 (shellcheck is not installed on the build hosts). Usage: audit_unset.py FILE..."""
import re
import sys

ALWAYS = {"HOME", "PATH", "PWD", "OLDPWD", "USER", "TMPDIR", "EUID", "UID", "RANDOM", "IFS", "LINENO", "PPID", "HOSTNAME", "SECONDS",
          "BASH_SOURCE", "BASH_VERSION", "FUNCNAME", "OPTARG", "OPTIND", "REPLY", "SHELL", "LANG", "PIPESTATUS", "BASHPID", "LOGNAME"}
ASSIGN = re.compile(r"(?<![\w$])([A-Za-z_]\w*)(?:\[[^\]]*\])?\+?=")
LOOP = re.compile(r"\bfor\s+([A-Za-z_]\w*)\s+in\b|\bread\s+(?:-\w+\s+)*([A-Za-z_][\w ]*)|\b(?:local|declare|typeset|export|readonly)\s+(?:-\w+\s+)?([A-Za-z_][\w =\"'$]*)|\bgetopts\s+\S+\s+([A-Za-z_]\w*)")
USE = re.compile(r"\$(?:\{([A-Za-z_]\w*)([^}]*)\}|([A-Za-z_]\w*))")


def strip(line):
    return "" if line.lstrip().startswith("#") else line


def audit(text):
    lines = [strip(l) for l in text.splitlines()]
    assigned = set(ALWAYS)
    for l in lines:
        assigned.update(ASSIGN.findall(l))
        for m in LOOP.finditer(l):
            for g in m.groups():
                if g:
                    assigned.update(re.findall(r"[A-Za-z_]\w*", re.sub(r"=\S*", "", g)))
    bad = {}
    for n, l in enumerate(lines, 1):
        for m in USE.finditer(l):
            name, rest, bare = m.group(1), m.group(2) or "", m.group(3)
            name = name or bare
            if name in assigned or rest[:1] in (":", "-", "=", "+", "?"):
                continue
            bad.setdefault(name, []).append(n)
    return bad


if __name__ == "__main__":
    for f in sys.argv[1:]:
        for name, at in sorted(audit(open(f, errors="replace").read()).items()):
            print(f"{f}:{at[0]}: ${name} read without a default and never assigned ({len(at)} uses)")
