#!/usr/bin/env python3
"""Turns status rows that claim "[x] <sha> + <test>" into proven rows.

A row is only "[x]" in a status file because someone wrote that a commit and a test exist. This tool checks it:
  1. every commit sha the row names is an ancestor of the integration tip (or of the 3.1 batch tree);
  2. exactly the tests the row names are run (a test path written in the row; when the row only says "its tests", the
     test files that commit itself touched), each once, however many rows cite it;
  3. one PASS / FAIL / NOT-FOUND / SKIP line per row id, and a TSV (id, status, evidence) that research-1202/tools/
     apply_status.py reads: only a PASS row is written as "[x] ..."; every other row gets a "verify-..." status, which
     apply_status never lets lower a row but never turns into [x].

PASS     the shas are in the tip and every test ran and passed
FAIL     a sha is not an ancestor of the tip, or a test failed, errored or timed out
NOT-FOUND a sha does not exist in the repository, a named test file is not at the tip, or the row names no test and
          no document
DOC-PASS  the row names no test (a map, a note, a route text) but cites a document that exists at the tip and is not
          empty, and the shas are in the tip; written as "[x] <sha> + doc <path>"
SKIP     the test ran but skipped everything (it proved nothing)

Usage (run from a checkout of the tip, on a machine that may run tests; the laptop must not):
  python3 tools/runs/verify-done-rows.py [--tip b8/integration] [--tree REF ...] [--files a.tsv b.tsv]
         [--out verified.tsv] [--timeout 300] [--dry-run]
  python3 tools/runs/verify-done-rows.py --selftest
Without --files it reads docs/*status*1202.tsv. --dry-run does steps 1 and the test lookup but runs nothing.
"""
import argparse
import datetime
import glob
import os
import re
import subprocess
import sys
import tempfile

SHA = re.compile(r"\b[0-9a-f]{7,40}\b")
DOC_PATH = re.compile(r"\b(?:[A-Za-z0-9_.-]+/)+[A-Za-z0-9_.-]+\.(?:md|txt|tsv|json)\b")
TEST_PATH = re.compile(r"\b(?:tests|mac/tools|tools)/[A-Za-z0-9_./-]*test_[A-Za-z0-9_.-]+\.(?:py|sh)\b")
DONE = re.compile(r"^\[x\]")


def git(repo, *args):
    p = subprocess.run(["git", "-C", repo, *args], capture_output=True, text=True, errors="replace")
    return p.returncode, p.stdout.strip()


def rows_from(files):
    """[(id, status, evidence, file)] for every '[x]' row, first file wins for a repeated id."""
    seen, out = set(), []
    for f in files:
        try:
            lines = open(f, encoding="utf-8", errors="replace").read().splitlines()
        except OSError as e:
            print(f"verify: cannot read {f}: {e}", file=sys.stderr)
            continue
        for ln in lines[1:]:
            p = ln.split("\t")
            if len(p) < 2 or not p[0].strip() or p[0] in seen:
                continue
            if DONE.match(p[1].strip()):
                seen.add(p[0])
                out.append((p[0].strip(), p[1].strip(), p[2].strip() if len(p) > 2 else "", f))
    return out


def shas_in(text, repo):
    """(resolved commits, unresolved tokens). A token needs a digit and a letter to count as a sha when it does not
    resolve; a seven or eight digit number counts only when it resolves (a date or a count is not a missing sha)."""
    good, bad = [], []
    for tok in dict.fromkeys(SHA.findall(text)):
        rc, kind = git(repo, "cat-file", "-t", tok)
        if rc == 0 and kind == "commit":
            good.append(tok)
        elif re.search(r"\d", tok) and re.search(r"[a-f]", tok):
            bad.append(tok)
    return good, bad


def in_tip(repo, sha, refs):
    return any(git(repo, "merge-base", "--is-ancestor", sha, r)[0] == 0 for r in refs)


def tests_for(repo, tip, text, shas):
    """(test paths present at the tip, test paths named but absent). Named paths win; else the sha's own test files."""
    named = list(dict.fromkeys(TEST_PATH.findall(text)))
    cands = named
    if not named:
        cands = []
        for s in shas:
            rc, out = git(repo, "diff-tree", "--no-commit-id", "--name-only", "-r", s)
            cands += [x for x in out.splitlines() if re.search(r"(^|/)test_[^/]+\.(py|sh)$", x)]
        cands = list(dict.fromkeys(cands))
    have = [c for c in cands if git(repo, "cat-file", "-e", f"{tip}:{c}")[0] == 0]
    gone = [c for c in cands if c not in have]
    return have, gone


def docs_for(repo, tip, text):
    """Documents the row cites that exist at the tip and are not empty (a document with no bytes proves nothing)."""
    out = []
    for c in dict.fromkeys(DOC_PATH.findall(text)):
        rc, size = git(repo, "cat-file", "-s", f"{tip}:{c}")
        if rc == 0 and size.isdigit() and int(size) > 0:
            out.append(c)
    return out


def run_test(work, path, timeout):
    """-> ('PASS'|'FAIL'|'SKIP', one line of output). tests/ files are unittest modules, the rest are scripts."""
    if path.endswith(".sh"):
        cmd = ["/bin/bash", path]
    elif path.startswith("tests/"):
        cmd = [sys.executable, "-B", "-W", "ignore", "-m", "unittest", path[:-3].replace("/", ".")]
    else:
        cmd = [sys.executable, "-B", path]
    try:
        p = subprocess.run(cmd, cwd=work, capture_output=True, text=True, errors="replace", timeout=timeout,
                           env=dict(os.environ, PYTHONDONTWRITEBYTECODE="1"))
    except subprocess.TimeoutExpired:
        return "FAIL", f"timed out after {timeout}s"
    out = (p.stdout or "") + (p.stderr or "")
    last = next((x for x in reversed(out.splitlines()) if x.strip()), "")
    if p.returncode != 0:
        return "FAIL", f"exit {p.returncode}: {last[:120]}"
    m = re.search(r"Ran (\d+) tests?", out)
    sk = re.search(r"skipped=(\d+)", out)
    if m and int(m.group(1)) == 0:
        return "SKIP", "no tests ran"
    if m and sk and int(sk.group(1)) >= int(m.group(1)):
        return "SKIP", f"all {m.group(1)} skipped"
    if not m and re.search(r"^SKIP\b", out, re.M):
        return "SKIP", "script printed SKIP"
    return "PASS", last[:120]


def verify(repo, work, tip, refs, rows, timeout, dry):
    """-> [(id, verdict, detail, evidence_for_pass)]"""
    cache, results = {}, []
    for rid, status, ev, _f in rows:
        text = status + " " + ev
        good, bad = shas_in(text, repo)
        if bad:
            results.append((rid, "NOT-FOUND", "sha not in the repository: " + ", ".join(bad), ""))
            continue
        if not good:
            results.append((rid, "NOT-FOUND", "the row names no commit", ""))
            continue
        off = [s for s in good if not in_tip(repo, s, refs)]
        if off:
            results.append((rid, "FAIL", "not an ancestor of " + "/".join(refs) + ": " + ", ".join(off), ""))
            continue
        have, gone = tests_for(repo, tip, text, good)
        if gone:
            results.append((rid, "NOT-FOUND", "test not at the tip: " + ", ".join(gone), ""))
            continue
        if not have:
            docs = docs_for(repo, tip, text)
            if docs:
                results.append((rid, "DOC-PASS", "document at the tip: " + ", ".join(docs),
                                " ".join(good) + " + doc " + ", ".join(docs)))
            else:
                results.append((rid, "NOT-FOUND", "the row names no test and cites no document that exists, non-empty, at the tip", ""))
            continue
        if dry:
            results.append((rid, "SKIP", "dry run, would run: " + ", ".join(have), ""))
            continue
        verdicts = []
        for t in have:
            if t not in cache:
                cache[t] = run_test(work, t, timeout)
            verdicts.append((t, cache[t]))
        bad_t = [(t, v) for t, v in verdicts if v[0] != "PASS"]
        if not bad_t:
            results.append((rid, "PASS", f"{len(have)} test file(s)", " ".join(good) + " + " + ", ".join(have)))
        else:
            kind = "SKIP" if all(v[0] == "SKIP" for _, v in bad_t) else "FAIL"
            results.append((rid, kind, "; ".join(f"{t}: {v[0]} {v[1]}" for t, v in bad_t), ""))
    return results


def write_tsv(path, results, tip_short):
    today = datetime.date.today().isoformat()
    lines = ["id\tstatus\tevidence"]
    for rid, verdict, detail, pass_ev in results:
        if verdict in ("PASS", "DOC-PASS"):
            how = "the cited tests passed" if verdict == "PASS" else "the cited document exists at the tip and is not empty"
            lines.append(f"{rid}\t[x] {pass_ev}\tverified {today} at {tip_short}: {how}")
        else:
            lines.append(f"{rid}\tverify-{verdict}: {detail}\tnot proven; the row keeps its earlier status")
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as fh:
        fh.write("\n".join(lines) + "\n")
    os.replace(tmp, path)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--tip", default="b8/integration")
    ap.add_argument("--tree", action="append", default=[], help="another ref a sha may be an ancestor of (3.1 batch tree)")
    ap.add_argument("--files", nargs="*")
    ap.add_argument("--repo", default=".")
    ap.add_argument("--out", default="verified-rows.tsv")
    ap.add_argument("--timeout", type=int, default=300)
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args(argv)
    if a.selftest:
        return selftest()
    repo = os.path.abspath(a.repo)
    rc, top = git(repo, "rev-parse", "--show-toplevel")
    if rc != 0:
        print("verify: not a git repository", file=sys.stderr)
        return 2
    rc, tip_sha = git(top, "rev-parse", "--verify", a.tip + "^{commit}")
    if rc != 0:
        print(f"verify: tip {a.tip} does not exist here", file=sys.stderr)
        return 2
    refs = [a.tip] + a.tree
    files = a.files or sorted(glob.glob(os.path.join(top, "docs", "*status*1202.tsv")))
    rows = rows_from(files)
    print(f"verify: {len(rows)} '[x]' rows from {len(files)} files; tip {a.tip} {tip_sha[:8]}")
    results = verify(top, top, a.tip, refs, rows, a.timeout, a.dry_run)
    for rid, verdict, detail, _ in results:
        print(f"{verdict:9} {rid}  {detail}")
    write_tsv(a.out, results, tip_sha[:8])
    n = {k: sum(1 for r in results if r[1] == k) for k in ("PASS", "DOC-PASS", "FAIL", "NOT-FOUND", "SKIP")}
    print(f"verify: {n}  wrote {a.out}")
    return 0 if n["FAIL"] == 0 and n["NOT-FOUND"] == 0 else 1


def selftest():
    """Planted rows in a throwaway repository: one passing, one failing, one whose sha is absent, plus the cases that
    must NOT pass (a commit off the tip, a skipped test, a row with no test)."""
    fails = []

    def arm(name, cond, shown=""):
        print(("ok   " if cond else "FAIL ") + name + ("" if cond else f"  [{shown}]"))
        if not cond:
            fails.append(name)

    with tempfile.TemporaryDirectory() as d:
        env = dict(os.environ, GIT_AUTHOR_NAME="t", GIT_AUTHOR_EMAIL="t@example.invalid", GIT_COMMITTER_NAME="t",
                   GIT_COMMITTER_EMAIL="t@example.invalid", GIT_CONFIG_GLOBAL="/dev/null", GIT_CONFIG_SYSTEM="/dev/null")

        def g(*args):
            p = subprocess.run(["git", "-C", d, *args], capture_output=True, text=True, env=env)
            assert p.returncode == 0, p.stderr
            return p.stdout.strip()

        def commit(files, msg):
            for rel, body in files.items():
                os.makedirs(os.path.dirname(os.path.join(d, rel)) or d, exist_ok=True)
                open(os.path.join(d, rel), "w").write(body)
            g("add", "-A")
            g("commit", "-qm", msg)
            return g("rev-parse", "--short=8", "HEAD")

        g("init", "-q", "-b", "tip")
        os.makedirs(os.path.join(d, "tests"))
        open(os.path.join(d, "tests/__init__.py"), "w").close()
        ok_sha = commit({"tests/test_planted_ok.py": "import unittest\nclass T(unittest.TestCase):\n    def test_a(self): self.assertTrue(True)\n"}, "ok")
        bad_sha = commit({"tests/test_planted_bad.py": "import unittest\nclass T(unittest.TestCase):\n    def test_a(self): self.assertEqual(1, 2)\n"}, "bad")
        skip_sha = commit({"tests/test_planted_skip.py": "import unittest\n@unittest.skip('no')\nclass T(unittest.TestCase):\n    def test_a(self): pass\n"}, "skip")
        doc_sha = commit({"docs/note.md": "a map, no test\n"}, "doc")
        empty_sha = commit({"docs/empty.md": ""}, "empty doc")
        g("checkout", "-q", "-b", "side")
        off_sha = commit({"tests/test_planted_off.py": "import unittest\nclass T(unittest.TestCase):\n    def test_a(self): pass\n"}, "off tip")
        g("checkout", "-q", "tip")
        absent = "0123abc4"
        tsv = os.path.join(d, "status.tsv")
        open(tsv, "w").write("\n".join([
            "id\tstatus\tevidence",
            f"R-OK\t[x] {ok_sha} + tests/test_planted_ok.py\t",
            f"R-BAD\t[x] {bad_sha} + tests/test_planted_bad.py\t",
            f"R-GONE\t[x] {absent} + tests/test_planted_ok.py\t",
            f"R-OFF\t[x] {off_sha} + its tests\t",
            f"R-SKIP\t[x] {skip_sha} + its test\t",
            f"R-NOTEST\t[x] {doc_sha} (a document)\t",
            f"R-DERIVED\t[x] {ok_sha} + its tests\t",
            f"R-DOC\t[x] {doc_sha} + doc docs/note.md\t",
            f"R-DOCEMPTY\t[x] {empty_sha} + doc docs/empty.md\t",
            f"R-DOCGONE\t[x] {doc_sha} + doc docs/missing.md\t",
            "R-OPEN\tneeds-run: something\t",
            ""]))
        rows = rows_from([tsv])
        arm("only the [x] rows are read (10 of 11)", len(rows) == 10, len(rows))
        runs = []
        real = globals()["run_test"]
        globals()["run_test"] = lambda work, path, timeout: (runs.append(path), real(work, path, timeout))[1]
        try:
            res = {r[0]: r for r in verify(d, d, "tip", ["tip"], rows, 60, False)}
        finally:
            globals()["run_test"] = real
        arm("a planted passing row is PASS", res["R-OK"][1] == "PASS", res["R-OK"])
        arm("a planted failing test is FAIL", res["R-BAD"][1] == "FAIL", res["R-BAD"])
        arm("a sha that is not in the tree is NOT-FOUND", res["R-GONE"][1] == "NOT-FOUND", res["R-GONE"])
        arm("a sha that exists but is off the tip is FAIL, not PASS", res["R-OFF"][1] == "FAIL" and "ancestor" in res["R-OFF"][2], res["R-OFF"])
        arm("a test that skips everything proves nothing (SKIP)", res["R-SKIP"][1] == "SKIP", res["R-SKIP"])
        arm("a row that names no test is NOT-FOUND", res["R-NOTEST"][1] == "NOT-FOUND", res["R-NOTEST"])
        arm("a document row with a sha in the tip is DOC-PASS", res["R-DOC"][1] == "DOC-PASS", res["R-DOC"])
        arm("an empty document is not DOC-PASS", res["R-DOCEMPTY"][1] == "NOT-FOUND", res["R-DOCEMPTY"])
        arm("a document that is not at the tip is not DOC-PASS", res["R-DOCGONE"][1] == "NOT-FOUND", res["R-DOCGONE"])
        arm("'its tests' falls back to the files the commit touched", res["R-DERIVED"][1] == "PASS", res["R-DERIVED"])
        out = os.path.join(d, "out.tsv")
        write_tsv(out, list(res.values()), "tip")
        got = {ln.split("\t")[0]: ln.split("\t")[1] for ln in open(out).read().splitlines()[1:]}
        arm("only PASS rows are written as [x]", sorted(k for k, v in got.items() if v.startswith("[x]")) == ["R-DERIVED", "R-DOC", "R-OK"], got)
        arm("a DOC-PASS row is written as '[x] <sha> + doc <path>'", got["R-DOC"] == f"[x] {doc_sha} + doc docs/note.md", got["R-DOC"])
        arm("a failed row is written as verify-FAIL", got["R-BAD"].startswith("verify-FAIL"), got["R-BAD"])
        # the status words must be the ones apply_status.py reads: its DONE pattern, copied here, matches [x] only
        done = re.compile(r"^(x-ready|\[x\].*|done(-3\.1|-with-notes| for digest [^;(]*)?|closed:[^;]*|moved:[^;]*)$", re.I)
        arm("apply_status would lift only the PASS and DOC-PASS rows to [x]",
            sorted(k for k, v in got.items() if done.match(v)) == ["R-DERIVED", "R-DOC", "R-OK"], got)
        # the test run counts each file once even when two rows cite it
        arm("a test cited by two rows runs once", runs.count("tests/test_planted_ok.py") == 1, runs)
    print("selftest:", "PASS" if not fails else "FAIL " + str(fails))
    return 0 if not fails else 1


if __name__ == "__main__":
    sys.exit(main())
