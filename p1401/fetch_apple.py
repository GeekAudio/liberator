"""Apple's own files, taken from Apple on the user's machine: one kext out of Apple's macOS installer package.

Why. The "AppleALC + AppleHDA" audio option and SimpleHDA need Apple's AppleHDA.kext. Our package must not carry Apple code,
so the tool fetches it from Apple's servers on the user's machine. Downloading the whole installer (about 15 GB) for one
kext is not needed: an xar package keeps a table of contents, and every member sits at a known place, so only the table of
contents and the one or two members that can hold the kext are fetched with byte ranges.

The chain that says the bytes are Apple's, with nothing trusted beyond Apple's catalog address:
  catalog (https, Apple's host) -> its Digest is the SHA-1 of the package's compressed table of contents -> the table of
  contents names each member's checksum -> the member is checked against it -> the kext is checked with codesign for an
  Apple signature where codesign exists (a Mac). Where it does not (a Windows PC building the stick) the result says
  "not checked", never "ok".

NOT USED FOR INSTALLS (12-02 measurement, kept as code and tests): Apple's real Sequoia and Tahoe InstallAssistant.pkg keep the
system only inside SharedSupport.dmg (a flat, uncompressed UDIF image holding an HFS+ volume), whose MobileAsset zip stores
payloadv2/payload.NNN chunks that start with the magic "pbzm", a u64 0x800000, then pbzx-style records (u64 8 MiB
uncompressed, u64 compressed length, data). The record data is incompressible (zlib ratio 1.0003) and neither /usr/bin/aa,
/usr/bin/yaa, compression_tool (lzfse, lz4, zlib, lzma) nor libcompression (63 algorithm ids from 0x100 to 0xb04) decodes
it, so the kext cannot be taken out of the package. The AppleALC option takes AppleHDA from the user's own Apple-installed
volume instead (p1401/apple_volume.py).

Nothing runs unless the flag is on (Policy.apple_audio_from_apple, default off): today's path stays as it is until a real
run proves this one. Every name that decides where the kext sits inside Apple's package is marked UNVERIFIED below.
"""
import hashlib
import io
import lzma
import os
import re
import shutil
import struct
import subprocess
import zlib

from p1401 import fullinstaller as fi
from p1401.fullinstaller import FullInstallerError

# UNVERIFIED until one real run: which macOS major carries an AppleHDA the Tahoe option can use (the OCLP rollback takes
# its copy from macOS 15), and which members of InstallAssistant.pkg hold the system payload. The patterns are tried in
# order against the table of contents; when none matches, the error lists what the package does hold so the next run
# can name the right one.
COMPONENTS = {
    "AppleHDA.kext": {"major": 15, "member_patterns": [r"(^|/)Payload$"], "package": fi.PACKAGE_NAME},
}
MAX_MEMBER = 3 << 30        # a member larger than this is not fetched
MAX_FETCHED = 6 << 30       # all members of one extraction together
MAX_KEXT_BYTES = 256 << 20  # a kext larger than this is not a kext
MAX_FILES = 20000


# --- reading a range of the remote package -------------------------------------------------------------------------

def _read_range(opener, url, start, length, exact=True):
    """Exactly `length` bytes of the package from `start`, or FullInstallerError (`exact` off: at most that many)."""
    stream, _t = opener(url, start)
    buf = bytearray()
    try:
        while len(buf) < length:
            b = stream.read(min(1 << 20, length - len(buf)))
            if not b:
                break
            buf += b
    finally:
        close = getattr(stream, "close", None)
        if close:
            close()
    if exact and len(buf) != length:
        raise FullInstallerError("Apple's server cut the transfer short")
    return bytes(buf)


def remote_toc(url, digest, opener=None):
    """(files, heap_offset) of the package at `url`, with the table of contents pinned to the catalog's Digest."""
    opener = opener or fi._open_range
    if not digest:
        raise FullInstallerError("Apple's catalog gave no digest for this package, so its contents cannot be trusted")
    head = _read_range(opener, url, 0, 28)
    if head[:4] != fi.XAR_MAGIC:
        raise FullInstallerError("this is not a macOS installer package (no xar header)")
    size, _v, clen, _u, _a = struct.unpack(">HHQQI", head[4:28])
    if clen > 64 << 20 or size > 4096:
        raise FullInstallerError("the package's table of contents is not a valid one")
    ctoc_and_ck = _read_range(opener, url, 0, size + clen + 64, exact=False)
    if len(ctoc_and_ck) < size + clen:
        raise FullInstallerError("the package's table of contents is cut short")
    if hashlib.sha1(ctoc_and_ck[size:size + clen]).hexdigest() != digest.lower():
        raise FullInstallerError("the package's table of contents is not the one Apple's catalog names")
    files, heap, toc_ok = fi.read_toc(io.BytesIO(ctoc_and_ck))
    if not toc_ok:
        raise FullInstallerError("the package's table of contents fails its own checksum")
    return files, heap


def fetch_member(url, member, heap, opener=None):
    """The member's bytes, checked against the checksum in the table of contents."""
    opener = opener or fi._open_range
    if member["length"] > MAX_MEMBER:
        raise FullInstallerError(f"{member['name']} is {member['length'] >> 20} MiB: too large to fetch for one file")
    fn = fi._alg(member["alg"])
    if not fn or not member["digest"]:
        raise FullInstallerError(f"{member['name']} has no checksum in the package; it is not used")
    data = _read_range(opener, url, heap + member["offset"], member["length"])
    if fn(data).hexdigest() != member["digest"]:
        raise FullInstallerError(f"{member['name']} fails its checksum")
    return data


# --- the payload: (gzip | zlib | pbzx | raw) -> cpio ---------------------------------------------------------------

def _unwrap(data):
    """The cpio byte stream inside a payload member, as an iterator of byte blocks."""
    if data[:4] == b"pbzx":
        pos = 12                                  # magic, then a big-endian flags word
        while pos + 16 <= len(data):
            _flags, ln = struct.unpack(">QQ", data[pos:pos + 16])
            pos += 16
            chunk = data[pos:pos + ln]
            pos += ln
            if len(chunk) != ln:
                raise FullInstallerError("the payload is cut short")
            yield lzma.decompress(chunk) if chunk[:6] == b"\xfd7zXZ\x00" else chunk
    elif data[:2] == b"\x1f\x8b":
        d = zlib.decompressobj(31)
        yield d.decompress(data)
    elif data[:1] == b"\x78":
        yield zlib.decompress(data)
    else:
        yield data


class _Reader:
    def __init__(self, blocks):
        self.blocks, self.buf = iter(blocks), b""

    def read(self, n):
        while len(self.buf) < n:
            nxt = next(self.blocks, None)
            if nxt is None:
                break
            self.buf += nxt
        out, self.buf = self.buf[:n], self.buf[n:]
        return out

    def skip(self, n):
        while n:
            got = self.read(min(n, 1 << 20))
            if not got:
                raise FullInstallerError("the payload is cut short")
            n -= len(got)


def cpio_entries(blocks):
    """(path, mode, data-reader, size) for each entry of a cpio stream (odc or newc); the caller must read or skip."""
    r = _Reader(blocks)
    while True:
        head = r.read(6)
        if len(head) < 6:
            return
        if head == b"070707":                      # odc: fixed 76-byte header, no padding
            rest = r.read(70)
            if len(rest) != 70:
                raise FullInstallerError("the payload is cut short")
            mode, namesize, size = int(rest[12:18], 8), int(rest[53:59], 8), int(rest[59:70], 8)
            pad = 0
            hdr_total = 76
        elif head in (b"070701", b"070702"):       # newc: 110-byte header, 4-byte alignment
            rest = r.read(104)
            if len(rest) != 104:
                raise FullInstallerError("the payload is cut short")
            f = [int(rest[i:i + 8], 16) for i in range(0, 104, 8)]
            mode, size, namesize = f[1], f[6], f[11]
            hdr_total = 110
            pad = 4
        else:
            raise FullInstallerError("the payload is not a cpio archive")
        if namesize > 4096:
            raise FullInstallerError("the payload has an absurd file name")
        name = r.read(namesize)[:-1].decode("utf-8", "replace")
        if pad:
            r.skip((-(hdr_total + namesize)) % pad)
        if name == "TRAILER!!!":
            return
        yield name, mode, r, size
        if pad:
            r.skip((-size) % pad)


def extract_kext(data, kext_name, dest):
    """Writes the kext folder named `kext_name` found in a payload member into `dest`; returns the number of files, or 0
    when this member does not hold it. Paths are kept inside the folder; a link that leaves it is refused."""
    root = None
    n = 0
    total = 0
    for name, mode, r, size in cpio_entries(_unwrap(data)):
        path = name[2:] if name.startswith("./") else name
        parts = path.split("/")
        if kext_name not in parts:
            r.skip(size)
            continue
        rel = parts[parts.index(kext_name) + 1:]
        if any(p in ("", "..") for p in rel):
            raise FullInstallerError(f"refused a path that leaves the kext: {name}")
        base = os.path.join(dest, kext_name)
        target = os.path.join(base, *rel) if rel else base
        kind = mode & 0o170000
        if kind == 0o040000:
            os.makedirs(target, exist_ok=True)
            r.skip(size)
        elif kind == 0o120000:                      # a link: its target is the entry's data
            link = r.read(size).decode("utf-8", "replace")
            if link.startswith("/") or ".." in link.split("/"):
                raise FullInstallerError(f"refused a link that leaves the kext: {name}")
            os.makedirs(os.path.dirname(target), exist_ok=True)
            if os.path.lexists(target):
                os.remove(target)
            os.symlink(link, target)
        elif kind == 0o100000:
            total += size
            if total > MAX_KEXT_BYTES or n >= MAX_FILES:
                raise FullInstallerError("this is larger than a kext can be; refused")
            os.makedirs(os.path.dirname(target), exist_ok=True)
            with open(target, "wb") as out:
                left = size
                while left:
                    b = r.read(min(left, 1 << 20))
                    if not b:
                        raise FullInstallerError("the payload is cut short")
                    out.write(b)
                    left -= len(b)
            os.chmod(target, mode & 0o777)
        else:
            r.skip(size)
            continue
        root = base
        n += 1
    return n if root else 0


# --- the signature, where this machine can check one ---------------------------------------------------------------

def apple_signature(kext_path, run=None):
    """"ok" (signed by Apple), "failed", or "unchecked" (no codesign here). Never "ok" without having run the check."""
    run = run or subprocess.run
    cs = shutil.which("codesign") or ("/usr/bin/codesign" if os.path.exists("/usr/bin/codesign") else "")
    if not cs:
        return "unchecked"
    try:
        r = run([cs, "--verify", "--strict", "-R=anchor apple", kext_path], capture_output=True, text=True, timeout=120)
    except (OSError, subprocess.SubprocessError):
        return "unchecked"
    return "ok" if r.returncode == 0 else "failed"


# --- the whole thing -----------------------------------------------------------------------------------------------

def plan(component="AppleHDA.kext", get=None):
    """What would be fetched, from where: the catalog's product for the component's macOS major and the package URL."""
    spec = COMPONENTS.get(component)
    if not spec:
        raise FullInstallerError(f"{component} is not a file this tool takes from Apple")
    product = fi.latest(spec["major"], get=get)
    if not product["url"].startswith("https://") or "apple.com" not in product["url"].split("/")[2]:
        raise FullInstallerError("the package is not on one of Apple's servers; refused")
    return {"component": component, "major": spec["major"], "product": product, "url": product["url"],
            "digest": product["digest"], "patterns": spec["member_patterns"], "source": "apple"}


def extract(component, dest, get=None, opener=None, signature=None):
    """Takes `component` out of Apple's package into `dest`. Returns {"path", "files", "member", "signature", "fetched"}."""
    p = plan(component, get=get)
    files, heap = remote_toc(p["url"], p["digest"], opener=opener)
    cands = sorted((f for f in files if any(re.search(pat, f["name"]) for pat in p["patterns"])), key=lambda f: f["length"])
    if not cands:
        raise FullInstallerError("none of the package's members matched what is expected to hold %s. It holds: %s"
                                 % (component, ", ".join(sorted(f["name"] for f in files)[:40])))
    fetched = 0
    for m in cands:
        if fetched + m["length"] > MAX_FETCHED:
            break
        data = fetch_member(p["url"], m, heap, opener=opener)
        fetched += len(data)
        os.makedirs(dest, exist_ok=True)
        n = extract_kext(data, component, dest)
        if n:
            path = os.path.join(dest, component)
            sig = (signature or apple_signature)(path)
            if sig == "failed":
                shutil.rmtree(path, ignore_errors=True)
                raise FullInstallerError(f"{component} from Apple's package is not signed by Apple; removed")
            return {"path": path, "files": n, "member": m["name"], "signature": sig, "fetched": fetched}
    raise FullInstallerError(f"{component} was not in the members that were fetched ({fetched >> 20} MiB)")


# --- the plans the audio options use -------------------------------------------------------------------------------

def audio_plan(tahoe_audio, from_apple, **kw):
    """Where the AppleHDA of the AppleALC option comes from: the user's own Apple-installed volume (apple_volume.plan).
    Flag off: the current path, unchanged. The catalog route in this module is no longer used for it."""
    from p1401 import apple_volume
    return apple_volume.plan(tahoe_audio, from_apple, **kw)


APPLE_NAMES = re.compile(r"^(AppleHDA[^/]*\.kext|.*\.kc)$", re.I)   # UNVERIFIED: what SimpleHDA's release bundles from Apple


def simplehda_plan(assets):
    """assets: {file name: url} of the author's release. Files that are Apple's are taken from Apple (never the author's
    url); the rest come from the author. Refuses a release whose Apple-named file has no Apple replacement."""
    plan_ = {"from_author": {}, "from_apple": []}
    for name, url in assets.items():
        if APPLE_NAMES.match(os.path.basename(name)):
            comp = os.path.basename(name)
            if comp not in COMPONENTS:
                raise FullInstallerError(f"{comp} is in SimpleHDA's release, is Apple's, and has no source at Apple here; "
                                         "SimpleHDA is then only linked for the user to install")
            plan_["from_apple"].append(comp)
        else:
            plan_["from_author"][name] = url
    return plan_
