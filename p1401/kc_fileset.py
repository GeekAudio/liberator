"""Reads a kernel collection (a Mach-O MH_FILESET such as BootKernelExtensions.kc) in pure Python and reports whether one of
its fileset entries could be turned back into a standalone kext. No tool is installed or run.

    python3 -m p1401.kc_fileset <kc file>                      lists the fileset entries
    python3 -m p1401.kc_fileset <kc file> <entry id>           loadability report for one entry (com.apple.driver.AppleRTC)
    python3 -m p1401.kc_fileset <kc file> <entry id> <out dir> also writes the raw slice of that entry for analysis

The slice is NOT a loadable kext: its pointers are still chained fixups that were resolved against this collection's
addresses. The report says, from the structure alone, what a relink would have to rebuild.
"""
import json
import os
import struct
import sys

MH_MAGIC_64 = 0xFEEDFACF
LC_SEGMENT_64, LC_SYMTAB, LC_DYSYMTAB, LC_UUID = 0x19, 0x2, 0xB, 0x1B
LC_BUILD_VERSION, LC_SOURCE_VERSION = 0x32, 0x2A
LC_DYLD_INFO, LC_DYLD_INFO_ONLY = 0x22, 0x80000022
LC_DYLD_CHAINED_FIXUPS, LC_FILESET_ENTRY = 0x80000034, 0x80000035
MH_KEXT_BUNDLE, MH_FILESET = 0xB, 0xC
CPU_X86_64 = 0x01000007
PTR_FORMATS = {7: "DYLD_CHAINED_PTR_ARM64E_KERNEL", 8: "DYLD_CHAINED_PTR_64_KERNEL_CACHE", 11: "DYLD_CHAINED_PTR_X86_64_KERNEL_CACHE"}
WALKED = (8, 11)    # formats whose 64-bit word layout _decode() reads
START_NONE, START_MULTI = 0xFFFF, 0x8000
# The unit of a chained pointer's "next" field, by pointer format (dyld's fixup-chains.h): 4 bytes for the arm64e and the 64-bit
# kernel-cache formats, ONE byte for the x86_64 kernel cache format (11). Using 4 for format 11 skipped three words in four.
STRIDE = {7: 4, 8: 4, 11: 1}
MAX_CHAIN = 1 << 22


class KCError(Exception):
    pass


def _u(fmt, data, off):
    try:
        return struct.unpack_from(fmt, data, off)
    except struct.error:
        raise KCError(f"the file ends inside a structure at offset {off:#x}") from None


def parse_header(data, off=0):
    """{"cputype","filetype","ncmds","cmds":[(cmd, offset, size)]} of the Mach-O header at `off` (64-bit little endian only)."""
    magic, cpu, _sub, ftype, ncmds, sizeofcmds, _fl, _r = _u("<8I", data, off)
    if magic != MH_MAGIC_64:
        raise KCError(f"not a 64-bit Mach-O at {off:#x} (magic {magic:#x})")
    cmds, p = [], off + 32
    for _ in range(ncmds):
        cmd, size = _u("<II", data, p)
        if size < 8 or p + size > off + 32 + sizeofcmds:
            raise KCError(f"load command at {p:#x} has size {size}")
        cmds.append((cmd, p, size))
        p += size
    return {"cputype": cpu, "filetype": ftype, "ncmds": ncmds, "cmds": cmds, "off": off}


def _name(raw):
    return raw.split(b"\0")[0].decode("ascii", "replace")


def segments(data, hdr):
    out = []
    for cmd, p, _size in hdr["cmds"]:
        if cmd == LC_SEGMENT_64:
            name, vmaddr, vmsize, fileoff, filesize, _mp, _ip, nsects, _fl = _u("<16s4Q2iII", data, p + 8)
            out.append({"name": _name(name), "vmaddr": vmaddr, "vmsize": vmsize, "fileoff": fileoff, "filesize": filesize,
                        "nsects": nsects, "cmd_offset": p})
    return out


def fileset_entries(data, hdr):
    """[{"id", "vmaddr", "fileoff"}] from the LC_FILESET_ENTRY commands."""
    out = []
    for cmd, p, size in hdr["cmds"]:
        if cmd == LC_FILESET_ENTRY:
            vmaddr, fileoff, eoff, _r = _u("<QQII", data, p + 8)
            out.append({"id": _name(data[p + eoff:p + size]), "vmaddr": vmaddr, "fileoff": fileoff})
    return out


def chained_fixups(data, hdr):
    """The collection's chained-fixups table: {"version","imports_count","imports_format","segments":{index: {...}}} or None."""
    for cmd, p, _size in hdr["cmds"]:
        if cmd == LC_DYLD_CHAINED_FIXUPS:
            dataoff, datasize = _u("<II", data, p + 8)
            version, starts_off, _imp, _sym, imports_count, imports_format, _symfmt = _u("<7I", data, dataoff)
            base = dataoff + starts_off
            seg_count = _u("<I", data, base)[0]
            segs = {}
            for i in range(seg_count):
                rel = _u("<I", data, base + 4 + 4 * i)[0]
                if not rel:
                    continue
                s = base + rel
                size, page_size, fmt, seg_off, max_ptr, page_count = _u("<IHHQIH", data, s)
                starts = list(_u(f"<{page_count}H", data, s + 22)) if page_count else []
                segs[i] = {"size": size, "page_size": page_size, "pointer_format": fmt, "segment_offset": seg_off,
                           "max_valid_pointer": max_ptr, "page_starts": starts}
            return {"version": version, "imports_count": imports_count, "imports_format": imports_format, "segments": segs,
                    "dataoff": dataoff, "datasize": datasize}
    return None


def _decode(raw):
    """One chained pointer of the kernel-cache formats: target(30) cacheLevel(2) diversity(16) addrDiv(1) key(2) next(12) isAuth(1)."""
    return {"target": raw & 0x3FFFFFFF, "level": (raw >> 30) & 3, "next": (raw >> 51) & 0xFFF, "auth": bool((raw >> 63) & 1)}


def walk_fixups(data, segs, fix):
    """Every chained pointer in the collection as (file offset, decoded pointer). Chains that leave the file or loop are cut
    and counted in the second return value, never followed blindly."""
    out, cut = [], 0
    for index, info in fix["segments"].items():
        if index >= len(segs):
            cut += 1
            continue
        seg = segs[index]
        fmt = info["pointer_format"]
        if fmt not in WALKED:
            cut += 1            # a format this reader does not decode: counted, never guessed at
            continue
        starts = info["page_starts"]
        for page, start in enumerate(starts):
            if start == START_NONE:
                continue
            chain_heads = []
            if start & START_MULTI:
                j = start & 0x7FFF
                while j < len(starts):
                    chain_heads.append(starts[j] & 0x7FFF)
                    if starts[j] & START_MULTI:
                        break
                    j += 1
            else:
                chain_heads.append(start)
            for head in chain_heads:
                off = seg["fileoff"] + page * info["page_size"] + head
                for _ in range(MAX_CHAIN):
                    if off + 8 > len(data):
                        cut += 1
                        break
                    ptr = _decode(struct.unpack_from("<Q", data, off)[0])
                    out.append((off, ptr))
                    if not ptr["next"]:
                        break
                    off += ptr["next"] * STRIDE.get(fmt, 4)
                else:
                    cut += 1
    return out, cut


def entry_header(data, entry):
    hdr = parse_header(data, entry["fileoff"])
    return hdr, segments(data, hdr)


def nlist_census(data, hdr):
    """Counts the entry's own symbol table: {"nsyms","undefined","defined","external"}; None when it has no LC_SYMTAB."""
    for cmd, p, _size in hdr["cmds"]:
        if cmd == LC_SYMTAB:
            symoff, nsyms, stroff, strsize = _u("<4I", data, p + 8)
            und = dfn = ext = 0
            for i in range(min(nsyms, 1 << 20)):
                _strx, ntype, _sect, _desc, _value = _u("<IBBHQ", data, symoff + 16 * i)
                if ntype & 0x0E == 0:
                    und += 1
                else:
                    dfn += 1
                if ntype & 1:
                    ext += 1
            return {"nsyms": nsyms, "undefined": und, "defined": dfn, "external": ext, "symoff": symoff, "stroff": stroff}
    return None


def dysymtab_census(data, hdr):
    """Relocation and indirect-symbol counts of the entry's LC_DYSYMTAB (None when absent)."""
    for cmd, p, _size in hdr["cmds"]:
        if cmd == LC_DYSYMTAB:
            f = _u("<18I", data, p + 8)
            return {"undefined": f[5], "indirect_symbols": f[13], "external_relocs": f[15], "local_relocs": f[17]}
    return None


def undefined_names(data, hdr, limit=5):
    for cmd, p, _size in hdr["cmds"]:
        if cmd == LC_SYMTAB:
            symoff, nsyms, stroff, strsize = _u("<4I", data, p + 8)
            names = []
            for i in range(min(nsyms, 1 << 20)):
                strx, ntype, _s, _d, _v = _u("<IBBHQ", data, symoff + 16 * i)
                if ntype & 0x0E == 0 and strx < strsize:
                    end = data.find(b"\0", stroff + strx)
                    names.append(data[stroff + strx:end].decode("ascii", "replace"))
                    if len(names) >= limit:
                        break
            return names
    return []


def analyze(data, entry_id):
    """Everything the loadability verdict rests on, measured from the bytes. Raises KCError for an unreadable file or an unknown entry."""
    top = parse_header(data)
    if top["filetype"] != MH_FILESET:
        raise KCError(f"filetype {top['filetype']:#x} is not MH_FILESET (0xc): this is not a kernel collection")
    entries = fileset_entries(data, top)
    by_id = {e["id"]: e for e in entries}
    if entry_id not in by_id:
        raise KCError(f"no fileset entry {entry_id!r}; the collection has {len(entries)} entries")
    segs = segments(data, top)
    fix = chained_fixups(data, top)
    ehdr, esegs = entry_header(data, by_id[entry_id])
    ranges = [(s["fileoff"], s["fileoff"] + s["filesize"], s["name"]) for s in esegs if s["filesize"]]
    own = lambda off: any(a <= off < b for a, b, _n in ranges)  # noqa: E731
    result = {"entry": entry_id, "cputype": top["cputype"], "entry_filetype": ehdr["filetype"], "entry_segments": esegs,
              "entry_load_commands": sorted({c for c, _p, _s in ehdr["cmds"]}), "collection_fixups": None,
              "entry_pointers": None, "symtab": nlist_census(data, ehdr), "entries_in_collection": len(entries)}
    result["own_chained_fixups"] = any(c in (LC_DYLD_CHAINED_FIXUPS, LC_DYLD_INFO, LC_DYLD_INFO_ONLY) for c, _p, _s in ehdr["cmds"])
    result["dysymtab"] = dysymtab_census(data, ehdr)
    result["undefined_examples"] = undefined_names(data, ehdr)
    own_fix = chained_fixups(data, ehdr)
    fix_used, seg_used, where = (own_fix, esegs, "the entry's own table") if own_fix else (fix, segs, "the collection's table")
    if fix_used:
        ptrs, cut = walk_fixups(data, seg_used, fix_used)
        mine = [p for off, p in ptrs if own(off)]
        by_level = {}
        for p in mine:
            by_level[p["level"]] = by_level.get(p["level"], 0) + 1
        # A pointer's target is an offset from the collection's base (the lowest vmaddr of its top-level segments). The collection's
        # own cache level is the one whose targets land inside some fileset entry of this file (0 in a boot collection, 3 in an
        # auxiliary one); every other level points into another collection. Inside the file a target is classified by the entry
        # that holds it: this entry, another entry (the kernel, a kext), or none.
        base = min((s["vmaddr"] for s in segs if s["vmsize"] or s["name"] != "__PRELINK_TEXT"), default=0)
        every = []
        for other in entries:
            try:
                _h, oseg = entry_header(data, other)
            except KCError:
                continue
            every += [(s["vmaddr"], s["vmaddr"] + s["vmsize"], other["id"]) for s in oseg if s["vmsize"]]

        def holder(p):
            v = base + p["target"]
            return next((n for a, b, n in every if a <= v < b), None)
        hits = {}
        for p in mine:
            hits.setdefault(p["level"], [0, 0])
            hits[p["level"]][1] += 1
            if holder(p):
                hits[p["level"]][0] += 1
        own_level = max(hits, key=lambda lvl: (hits[lvl][0] / hits[lvl][1], hits[lvl][1]), default=None)
        self_refs, other_entries, other_collections, unplaced = 0, {}, {}, 0
        for p in mine:
            if p["level"] != own_level:
                other_collections[p["level"]] = other_collections.get(p["level"], 0) + 1
                continue
            n = holder(p)
            if n == entry_id:
                self_refs += 1
            elif n:
                other_entries[n] = other_entries.get(n, 0) + 1
            else:
                unplaced += 1
        result["collection_fixups"] = {"version": fix_used["version"], "imports_count": fix_used["imports_count"], "table": where,
                                       "pointer_formats": sorted({PTR_FORMATS.get(i["pointer_format"], str(i["pointer_format"])) for i in fix_used["segments"].values()}),
                                       "total_pointers": len(ptrs), "chains_cut": cut}
        result["entry_pointers"] = {"count": len(mine), "own_level": own_level, "by_cache_level": by_level, "self_references": self_refs,
                                    "other_entries": other_entries, "other_collections": other_collections, "unplaced": unplaced,
                                    "auth": sum(1 for p in mine if p["auth"])}
    return result


def verdict(r):
    """([reasons], "relinkable" | "not relinkable by a simple extraction" | "UNKNOWN") from analyze()'s facts only.
    A kext can be linked again only if the link inputs survive: the symbol each external use refers to (a bind in the fixup
    table or an external relocation) for every undefined symbol. Pointers that were resolved into the collection's addresses and
    code that was patched in place do not say which symbol they were."""
    why = []
    if r["entry_filetype"] != MH_KEXT_BUNDLE:
        why.append(f"the entry's filetype is {r['entry_filetype']:#x}, not MH_KEXT_BUNDLE (0xb)")
    if r["collection_fixups"] is None:
        return why + ["the collection has no LC_DYLD_CHAINED_FIXUPS table, so its pointers could not be classified"], "UNKNOWN"
    cf, ep, st, dy = r["collection_fixups"], r["entry_pointers"], r["symtab"], r["dysymtab"] or {}
    outside = ep["count"] - ep["self_references"]
    why.append(f"{cf['table']} uses {', '.join(cf['pointer_formats'])} with {cf['imports_count']} imports: its pointers are resolved to the "
               f"collection's addresses and carry no symbol name")
    top = sorted(ep["other_entries"].items(), key=lambda kv: -kv[1])[:3]
    why.append(f"the entry holds {ep['count']} chained pointers in a collection whose own cache level is {ep['own_level']}: "
               f"{ep['self_references']} point into the entry itself, {sum(ep['other_entries'].values())} into other entries of this file"
               + (f" ({', '.join(f'{n} x{c}' for n, c in top)})" if top else "")
               + f", {sum(ep['other_collections'].values())} into other collections"
               + (f" (levels {sorted(ep['other_collections'])})" if ep["other_collections"] else "")
               + (f", {ep['unplaced']} at no known entry" if ep["unplaced"] else ""))
    undefined = (st or {}).get("undefined", 0)
    if st is None:
        why.append("the entry has no LC_SYMTAB: its undefined symbols are not recorded at all")
    else:
        why.append(f"the symbol table names {undefined} undefined symbols (e.g. {', '.join(r['undefined_examples'][:3])}) "
                   f"but the entry has {dy.get('external_relocs', 0)} external relocations and {dy.get('indirect_symbols', 0)} indirect-symbol entries")
    has_use_info = cf["imports_count"] > 0 or dy.get("external_relocs", 0) > 0
    if undefined == 0 and outside == 0:
        return why, "relinkable"
    if has_use_info:
        return why, "relinkable"
    return why + [f"{undefined} undefined symbols and {outside} outside pointers exist, but nothing records which symbol each use refers to; "
                  "the uses would have to be recovered by matching addresses against the boot collection's symbol tables and "
                  "patched instruction bytes, which is a re-implementation of the linker and not an extraction"], \
        "not relinkable by a simple extraction"


def render(r):
    why, v = verdict(r)
    lines = [f"{r['entry']}: {v.upper() if v == 'UNKNOWN' else v}"]
    lines += ["  - " + w for w in why]
    lines.append("  segments: " + ", ".join(f"{s['name']}@{s['fileoff']:#x}+{s['filesize']:#x}" for s in r["entry_segments"]))
    lines.append("  UNVERIFIED: whether kmutil accepts a rebuilt kext; this is a statement about the structure, not a kmutil run.")
    return "\n".join(lines)


def write_slice(data, entry_id, out_dir):
    """Writes <out_dir>/<entry id>.slice (the entry's header and segment bytes, load-command file offsets rewritten to the slice)
    and <entry id>.report.json. The slice is for analysis; its pointers are still chained and it is not loadable."""
    top = parse_header(data)
    by_id = {e["id"]: e for e in fileset_entries(data, top)}
    if entry_id not in by_id:
        raise KCError(f"no fileset entry {entry_id!r}")
    ehdr, esegs = entry_header(data, by_id[entry_id])
    hsize = 32 + sum(s for _c, _p, s in ehdr["cmds"])
    out = bytearray(data[ehdr["off"]:ehdr["off"] + hsize])
    cursor = (hsize + 0x3FFF) & ~0x3FFF
    out += b"\0" * (cursor - len(out))
    for seg in esegs:
        if not seg["filesize"]:
            continue
        rel = seg["cmd_offset"] - ehdr["off"]
        struct.pack_into("<Q", out, rel + 8 + 16 + 16, cursor)         # fileoff
        out += data[seg["fileoff"]:seg["fileoff"] + seg["filesize"]]
        cursor = len(out)
        pad = (-cursor) % 0x4000
        out += b"\0" * pad
        cursor += pad
    os.makedirs(out_dir, exist_ok=True)
    path = os.path.join(out_dir, entry_id + ".slice")
    with open(path, "wb") as fh:
        fh.write(out)
    return path


def main(argv):
    if not argv or len(argv) > 3:
        print(__doc__.strip().split("\n\n")[0])
        return 2
    with open(argv[0], "rb") as fh:
        data = fh.read()
    try:
        if len(argv) == 1:
            top = parse_header(data)
            for e in fileset_entries(data, top):
                print(e["id"])
            return 0
        r = analyze(data, argv[1])
        print(render(r))
        if len(argv) == 3:
            path = write_slice(data, argv[1], argv[2])
            with open(os.path.join(argv[2], argv[1] + ".report.json"), "w") as fh:
                json.dump(r, fh, indent=1, default=str)
            print(f"  raw slice written: {path} (not loadable)")
        return 0 if verdict(r)[1] != "UNKNOWN" else 1
    except KCError as error:
        print(f"STOP kc: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
