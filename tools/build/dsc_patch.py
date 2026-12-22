#!/usr/bin/env python3
"""The recipe that turns Apple's DriverKit dyld cache into the cache the kit needs, so the kit ships the recipe and never the cache.

    python3 tools/build/dsc_patch.py make <apple cache> <patched cache> <recipe.json>   offsets, old byte, new byte, owning dylib
    python3 tools/build/dsc_patch.py apply <recipe.json> <apple cache> <out cache>      patch a copy, refuse on any mismatch, re-sign

make compares the two files up to Apple's code signature and skips the signature fields of the header (bytes 40-55), which a
re-sign rewrites. apply checks the source's sha256 against the recipe, checks EVERY old byte before it writes anything, writes a
copy (never the source), then runs the recipe's re-sign command on the copy. Standard library only (Python 3.9 safe).
"""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
import dsc_header  # noqa: E402
from p1401.dsc_patch import RESIGN, apply_recipe  # noqa: E402,F401

SIG_FIELDS = range(40, 56)         # codeSignatureOffset and codeSignatureSize in the header


def make_recipe(apple, patched):
    a, b = dsc_header.describe(apple), dsc_header.describe(patched)
    if a["uuid"] != b["uuid"]:
        raise ValueError("the two caches have different uuids: not the same build, no recipe")
    limit = min(a["codesig"][0], b["codesig"][0])
    da, db = a["data"], b["data"]
    patches = []
    for off in range(limit):
        if da[off] != db[off] and off not in SIG_FIELDS:
            image, _addr = dsc_header.image_at(a, off)
            patches.append({"offset": off, "old": da[off], "new": db[off], "image": image})
    return {"format": 1, "base_sha256": a["sha256"], "base_size": a["size"], "uuid": a["uuid"], "patches": patches,
            "resign": RESIGN}


def main(argv):
    try:
        if len(argv) == 4 and argv[0] == "make":
            rec = make_recipe(argv[1], argv[2])
            with open(argv[3], "w") as fh:
                json.dump(rec, fh, indent=1)
            print(f"{len(rec['patches'])} patch byte(s) over base {rec['base_sha256'][:20]}")
            for p in rec["patches"]:
                print(f"  offset {p['offset']} ({p['offset']:#x}): {p['old']:#04x} -> {p['new']:#04x}  in {p['image']}")
        elif len(argv) == 4 and argv[0] == "apply":
            with open(argv[1]) as fh:
                print("sha256", apply_recipe(json.load(fh), argv[2], argv[3]))
        else:
            print(__doc__)
            return 2
    except (OSError, ValueError, KeyError) as error:
        print(f"STOP {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
