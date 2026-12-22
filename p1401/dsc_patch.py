"""Applies the DriverKit cache recipe (kit/system/driverkit/dsc-recipe.json) to Apple's own cache on the user's machine.

The recipe is 8 libdyld bytes (offset, old, new) over a base pinned by sha256. apply_recipe checks the base and EVERY old byte
before writing anything, writes a patched copy (never the source), and signs it with p1401/dsc_sign.py. The tool that makes a
recipe from two caches is tools/build/dsc_patch.py. Standard library only.
"""
import hashlib
import json
import os

from . import dsc_sign

RESIGN = "dsc_sign"          # how the kit's own copy was signed; the recipe names it so an unknown method is refused


def load_recipe(path):
    with open(path) as fh:
        return json.load(fh)


def apply_recipe(recipe, src, dst):
    """Patched, re-signed copy of `src` at `dst`. Returns the sha256 of the result. Raises ValueError and writes nothing when the
    source is not the recipe's base or any old byte differs."""
    with open(src, "rb") as fh:
        data = bytearray(fh.read())
    got = hashlib.sha256(bytes(data)).hexdigest()
    if got != recipe["base_sha256"]:
        raise ValueError(f"{src} is not the base this recipe was made for (sha256 {got[:20]}, want {recipe['base_sha256'][:20]})")
    if recipe.get("resign") != RESIGN:
        raise ValueError(f"unknown re-sign method {recipe.get('resign')!r}")
    bad = [p for p in recipe["patches"] if p["offset"] >= len(data) or data[p["offset"]] != p["old"]]
    if bad:
        raise ValueError(f"{len(bad)} of {len(recipe['patches'])} patch bytes do not hold the expected old value; nothing written "
                         f"(first at offset {bad[0]['offset']})")
    for p in recipe["patches"]:
        data[p["offset"]] = p["new"]
    out = dsc_sign.sign_bytes(bytes(data))
    part = dst + ".part"
    with open(part, "wb") as fh:
        fh.write(out)
    os.replace(part, dst)
    return hashlib.sha256(out).hexdigest()
