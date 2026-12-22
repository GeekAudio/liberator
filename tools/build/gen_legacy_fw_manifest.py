"""Builds p1401/legacy_nvidia_firmware.json from the pinned linux-firmware sha256 list (RNV-N7).

Input: the research list `coverage/nvidia_legacy_firmware.sha256`, whose first line is a comment naming the tag and commit and
whose other lines are `sha256  bytes  path`. Output: {tag, commit, chips: {chip: [{path, sha256, bytes}]}}. Nothing is
downloaded here; the file only names what a fetch must verify. Run: gen_legacy_fw_manifest.py <list> <out.json>"""
import json
import re
import sys


def build(text):
    head = text.splitlines()[0]
    tag = re.search(r"tag (\d{8})", head)
    commit = re.search(r"commit ([0-9a-f]{40})", head)
    if not tag or not commit:
        raise SystemExit("first line must name 'tag YYYYMMDD' and a 40-hex commit")
    chips = {}
    for line in text.splitlines()[1:]:
        if not line.strip() or line.startswith("#"):
            continue
        parts = line.split()
        if len(parts) != 3 or not re.fullmatch(r"[0-9a-f]{64}", parts[0]) or not parts[1].isdigit():
            raise SystemExit("bad line: " + line)
        sha, size, path = parts
        m = re.fullmatch(r"nvidia/([a-z0-9]+)/(.+)", path)
        if not m:
            raise SystemExit("path outside nvidia/<chip>/: " + path)
        chips.setdefault(m.group(1), []).append({"path": path, "sha256": sha, "bytes": int(size)})
    for files in chips.values():
        files.sort(key=lambda f: f["path"])
    return {"tag": tag.group(1), "commit": commit.group(1), "chips": dict(sorted(chips.items()))}


if __name__ == "__main__":
    with open(sys.argv[1]) as fh:
        out = build(fh.read())
    with open(sys.argv[2], "w") as fh:
        json.dump(out, fh, indent=1, sort_keys=True)
        fh.write("\n")
    print(len(out["chips"]), "chips,", sum(len(v) for v in out["chips"].values()), "files")
