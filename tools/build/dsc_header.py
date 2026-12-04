#!/usr/bin/env python3
"""Reads the header of a dyld shared cache and compares two of them (APL-AF6: is the kit's DriverKit cache Apple's own?).

    python3 tools/build/dsc_header.py <cache>                 sha256, size, uuid, mappings, image count and the dylib list
    python3 tools/build/dsc_header.py <cache A> <cache B>     the same for both, then what differs: uuid, mappings, dylibs only in
                                                        one, dylibs at another address, and (equal sizes) how many 4 KiB pages
                                                        differ

Standard library only (Python 3.9 safe). The layout is dyld_cache_header: magic at 0, mapping offset and count at 16 and 20,
uuid at 88, code signature offset and size at 40 and 48, local symbols at 72 and 80, images offset and count at 0x1C0 and 0x1C4
(0x18 and 0x1C in older caches). Nothing is run or installed; a field that cannot be read is reported, never guessed.
"""
import hashlib
import os
import struct
import sys


def describe(path):
    """{"sha256","size","magic","uuid","mappings":[(addr,size,fileoff,maxprot,initprot)],"images":{path: address},"codesig":(off,size),
    "symbols":(off,size)} of one cache; raises ValueError when it is not a dyld cache."""
    with open(path, "rb") as fh:
        data = fh.read()
    if data[:7] != b"dyld_v1":
        raise ValueError(f"{path} is not a dyld shared cache (magic {data[:16]!r})")
    h = hashlib.sha256(data).hexdigest()
    mapping_off, mapping_n = struct.unpack_from("<II", data, 16)
    old_off, old_n = struct.unpack_from("<II", data, 24)
    new_off, new_n = struct.unpack_from("<II", data, 0x1C0) if mapping_off >= 0x1C8 else (0, 0)
    images_off, images_n = (new_off, new_n) if new_n else (old_off, old_n)
    mappings = [struct.unpack_from("<QQQII", data, mapping_off + 32 * i) for i in range(mapping_n)]
    images = {}
    for i in range(images_n):
        addr, _mtime, _inode, path_off, _pad = struct.unpack_from("<QQQII", data, images_off + 32 * i)
        end = data.find(b"\0", path_off)
        images[data[path_off:end].decode("utf-8", "replace")] = addr
    return {"sha256": h, "size": len(data), "magic": data[:16].split(b"\0")[0].decode("ascii", "replace"),
            "uuid": data[88:104].hex(), "mappings": mappings, "images": images,
            "codesig": struct.unpack_from("<QQ", data, 40), "symbols": struct.unpack_from("<QQ", data, 72), "data": data}


def image_at(d, offset):
    """(image path, address) of the dylib whose start is the nearest at or below the address `offset` maps to, or (None, None) when
    the offset is in no mapping (header, signature). A dylib's own size is not in the header, so this is the nearest start."""
    for addr, size, fileoff, _mx, _ix in d["mappings"]:
        if fileoff <= offset < fileoff + size:
            va = addr + (offset - fileoff)
            below = [(a, n) for n, a in d["images"].items() if a <= va]
            return (max(below)[1], max(below)[0]) if below else (None, None)
    return None, None


def render(path, d):
    lines = [f"{path}: {d['size']} bytes, sha256 {d['sha256']}", f"  magic {d['magic']!r}, uuid {d['uuid']}",
             f"  code signature {d['codesig'][1]} bytes at {d['codesig'][0]:#x}; local symbols {d['symbols'][1]} bytes at {d['symbols'][0]:#x}",
             f"  {len(d['mappings'])} mapping(s):"]
    lines += [f"    {a:#x} +{s:#x} at file {o:#x} prot {mx}/{ix}" for a, s, o, mx, ix in d["mappings"]]
    lines.append(f"  {len(d['images'])} dylib(s): " + ", ".join(sorted(d["images"])[:6]) + (" ..." if len(d["images"]) > 6 else ""))
    return "\n".join(lines)


def compare(path_a, path_b):
    a, b = describe(path_a), describe(path_b)
    out = [render(path_a, a), render(path_b, b), "differences:"]
    if a["sha256"] == b["sha256"]:
        return "\n".join(out + ["  none: the two files are byte-identical"])
    out.append(f"  uuid {'equal' if a['uuid'] == b['uuid'] else 'DIFFERENT'}; size {a['size']} vs {b['size']}; "
               f"mappings {len(a['mappings'])} vs {len(b['mappings'])}"
               + ("" if a["mappings"] == b["mappings"] else " (mapping table differs)"))
    only_a, only_b = sorted(set(a["images"]) - set(b["images"])), sorted(set(b["images"]) - set(a["images"]))
    moved = sorted(k for k in set(a["images"]) & set(b["images"]) if a["images"][k] != b["images"][k])
    out.append(f"  dylibs: {len(a['images'])} vs {len(b['images'])}; {len(only_a)} only in A, {len(only_b)} only in B, "
               f"{len(moved)} at another address")
    out += [f"      only in A: {x}" for x in only_a[:8]] + [f"      only in B: {x}" for x in only_b[:8]]
    out += [f"      moved: {x} {a['images'][x]:#x} vs {b['images'][x]:#x}" for x in moved[:5]]
    if a["size"] == b["size"]:
        da, db = a["data"], b["data"]
        pages = sum(1 for i in range(0, len(da), 4096) if da[i:i + 4096] != db[i:i + 4096])
        out.append(f"  same size: {pages} of {(len(da) + 4095) // 4096} 4 KiB pages differ")
    else:
        da, db = a["data"], b["data"]
        n = min(len(da), len(db))
        first = next((i for i in range(0, n, 16) if da[i:i + 16] != db[i:i + 16]), n)
        out.append(f"  sizes differ; the first 16-byte block that differs is at {first:#x}")
    out.append("  reading: a different uuid and different dylib list is a different build; the same uuid and list with different pages "
               "means the bytes were modified after Apple built it")
    return "\n".join(out)


def main(argv):
    try:
        if len(argv) == 1:
            print(render(argv[0], describe(argv[0])))
        elif len(argv) == 2:
            print(compare(argv[0], argv[1]))
        else:
            print(__doc__)
            return 2
    except (OSError, ValueError, struct.error) as error:
        print(f"STOP {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
