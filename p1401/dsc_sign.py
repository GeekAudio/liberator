#!/usr/bin/env python3
"""Ad-hoc code signature for a dyld shared cache, written byte for byte as the Beta 7 kit's cache carries it.

    python3 -m p1401.dsc_sign sign <cache>      replace the signature of <cache> in place (the body before it is never changed)
    python3 -m p1401.dsc_sign check <cache>     recompute the signature from the body and say whether it equals the one in the file

Why not `codesign -s -`: on a dyld cache it adds a 120-byte scatter table the kit's signature does not have (measured 12-02: the
CodeDirectory is 213,816 bytes against the kit's 213,696). The layout here is read from the kit's file: SuperBlob (0xfade0cc0)
with a CodeDirectory v2.4 (adhoc, sha256, 4 KiB pages, 2 special slots, identifier com.apple.dyld.cache.x86_64.development,
execSeg limit = the first mapping's size), an empty requirements blob, and an empty CMS wrapper, zero-padded to a multiple of
16 KiB; the header's code-signature size field (offset 48) is updated. `check` on the kit's own file proves the layout.
Standard library only (Python 3.9 safe).
"""
import hashlib
import os
import struct
import sys

IDENT = b"com.apple.dyld.cache.x86_64.development"
PAGE = 4096
PAD = 16384
EMPTY_REQUIREMENTS = struct.pack(">III", 0xFADE0C01, 12, 0)
CMS_WRAPPER = struct.pack(">II", 0xFADE0B01, 8)


def signature(body, exec_limit, ident=IDENT):
    """The padded signature blob for `body` (everything before the signature)."""
    pages = [hashlib.sha256(body[i:i + PAGE]).digest() for i in range(0, len(body), PAGE)]
    ident_off = 88
    hash_off = ident_off + len(ident) + 1 + 2 * 32
    specials = hashlib.sha256(EMPTY_REQUIREMENTS).digest() + bytes(32)      # slot -2 (requirements), slot -1 (Info.plist, none)
    cd_len = hash_off + 32 * len(pages)
    cd = struct.pack(">IIIIIIIII", 0xFADE0C02, cd_len, 0x20400, 0x2, hash_off, ident_off, 2, len(pages), len(body))
    cd += bytes([32, 2, 0, 12]) + struct.pack(">IIII", 0, 0, 0, 0) + struct.pack(">QQQQ", 0, 0, exec_limit, 0)
    cd += ident + b"\0" + specials + b"".join(pages)
    assert len(cd) == cd_len, (len(cd), cd_len)
    blobs = [(0, cd), (2, EMPTY_REQUIREMENTS), (0x10000, CMS_WRAPPER)]
    body_parts, offs, at = [], [], 12 + 3 * 8
    for _t, b in blobs:
        gap = -at % 8                               # the kit's blobs each start on an 8-byte boundary
        body_parts.append(bytes(gap) + b)
        offs.append(at + gap)
        at += gap + len(b)
    sb = struct.pack(">III", 0xFADE0CC0, at, len(blobs))
    sb += b"".join(struct.pack(">II", t, o) for (t, _b), o in zip(blobs, offs, strict=False)) + b"".join(body_parts)
    return sb + bytes(-len(sb) % PAD)


def _split(data):
    if data[:7] != b"dyld_v1":
        raise ValueError("not a dyld shared cache")
    sig_off, sig_size = struct.unpack_from("<QQ", data, 40)
    if not 0 < sig_off <= len(data):
        raise ValueError("the header has no usable code-signature offset")
    map_off, map_n = struct.unpack_from("<II", data, 16)
    if map_n < 1:
        raise ValueError("the cache has no mappings")
    exec_limit = struct.unpack_from("<Q", data, map_off + 8)[0]
    return sig_off, sig_size, exec_limit


def sign_bytes(data):
    """The cache with its signature replaced. The header's signature-size field is page 0 of what the hashes cover, so it is set to
    its final value BEFORE hashing (the length of the signature does not depend on the hashes, only on the body length)."""
    sig_off, _size, exec_limit = _split(data)
    body = bytearray(data[:sig_off])
    final = len(signature(bytes(body), exec_limit))
    struct.pack_into("<Q", body, 48, final)
    return bytes(body) + signature(bytes(body), exec_limit)


def sign_file(path):
    with open(path, "rb") as fh:
        data = fh.read()
    out = sign_bytes(data)
    part = path + ".part"
    with open(part, "wb") as fh:
        fh.write(out)
    os.replace(part, path)


def check_bytes(data):
    return sign_bytes(data) == bytes(data)


def main(argv):
    try:
        if len(argv) == 2 and argv[0] == "sign":
            sign_file(argv[1])
            print("signed", argv[1])
        elif len(argv) == 2 and argv[0] == "check":
            with open(argv[1], "rb") as fh:
                same = check_bytes(fh.read())
            print("signature " + ("IDENTICAL to the recomputed one" if same else "DIFFERS from the recomputed one"))
            return 0 if same else 1
        else:
            print(__doc__)
            return 2
    except (OSError, ValueError, struct.error) as error:
        print(f"STOP {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
