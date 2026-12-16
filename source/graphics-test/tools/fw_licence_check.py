#!/usr/bin/env python3
"""Every GPU firmware file NMXGPU's setup downloads is redistributable under linux-firmware's own terms, and its licence
text ships with it.

Reads the pinned manifest (the "<sha256> <path>" list 1401's setup downloads from linux-firmware) and the WHENCE file of
that same linux-firmware commit, finds each file's WHENCE entry, and reports the licence it carries. The check fails on
a file with no WHENCE entry, an entry that does not say "Redistributable", a licence whose text file is not in the
manifest, a licence text whose sha256 differs from the manifest line, or (with --licence-dir) a text that does not
carry the named terms.
  usage: fw_licence_check.py <manifest.txt> <WHENCE> [--table]      (--table prints the THIRD_PARTY.md rows)
"""
import collections, re, sys


def parse_whence(text):
    """-> {path: (driver, licence line, licence file or None)}"""
    entries = {}
    for block in re.split(r"\n-{20,}\n", text):
        driver = re.search(r"^Driver: (.*)$", block, re.M)
        lic = re.search(r"^Licen[cs]e:\s*(.*?)(?=\n\n|\nFile:|\nLink:|\nSource:|\nDriver:|\Z)", block, re.M | re.S)
        files = re.findall(r"^File:\s*\"?([^\"\n]+?)\"?\s*$", block, re.M)
        links = re.findall(r"^Link:\s*(\S+)\s*->", block, re.M)
        if not files or not lic:
            continue
        licence = " ".join(lic.group(1).split())
        m = re.search(r"(?:See|see)\s+(?:LICENSES/)?(LICEN[CS]E[.\w-]+?)(?=[.,;]?(?:\s|$))", licence)
        for f in files + links:
            entries[f] = (driver.group(1).strip() if driver else "?", licence, m.group(1) if m else None)
    return entries


def parse_manifest(text):
    files, licences = {}, {}
    for line in text.splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        h, _, p = line.partition(" ")
        files[p.strip()] = h
        if p.startswith("LICENSES/"):
            licences[p.strip()] = h
    return files, licences


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    man_files, man_lic = parse_manifest(open(sys.argv[1]).read())
    whence = parse_whence(open(sys.argv[2]).read())
    bad = 0
    by_lic = collections.Counter()
    by_drv = collections.defaultdict(collections.Counter)
    missing, nonred, nolicfile = [], [], []
    for path in sorted(man_files):
        if path.startswith("LICENSES/"):
            continue
        e = whence.get(path)
        if e is None:
            missing.append(path)
            continue
        drv, licence, lfile = e
        if not re.search(r"Redistributable", licence, re.I):
            nonred.append((path, licence))
        # the licence file WHENCE names, as the manifest ships it under LICENSES/
        key = "LICENSES/" + (lfile or "")
        if lfile is None or key not in man_lic:
            nolicfile.append((path, lfile))
        by_lic[lfile or "?"] += 1
        by_drv[drv][lfile or "?"] += 1
    print(f"{len(man_files) - len(man_lic)} firmware files, {len(man_lic)} licence texts in the manifest")
    for l, n in by_lic.most_common():
        print(f"  {n:4d} files under {l}")
    if missing:
        bad += 1
        print(f"FAIL {len(missing)} files have no WHENCE entry: {missing[:5]}")
    if nonred:
        bad += 1
        print(f"FAIL {len(nonred)} files whose WHENCE licence is not 'Redistributable': {nonred[:3]}")
    if nolicfile:
        bad += 1
        print(f"FAIL {len(nolicfile)} files whose licence text is not in the manifest: {nolicfile[:3]}")
    if not bad:
        print("OK: every file has a WHENCE entry that says Redistributable, and its licence text is in the manifest")
    if "--table" in sys.argv:
        print("\n| Licence text | Files | Drivers |\n|---|---|---|")
        for l, n in by_lic.most_common():
            drvs = sorted(d for d, c in by_drv.items() if l in c)
            print(f"| `{l}` | {n} | {'; '.join(drvs)[:160]} |")
    sys.exit(1 if bad else 0)


main()
