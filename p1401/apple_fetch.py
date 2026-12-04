"""Fetches one Apple file from Apple, on the user's machine, and checks it before anything uses it.

Apple's own files are never part of a kit or a release package. A kit names them in its manifest (tools/build/v3_kit.py,
"apple_fetch"); this module is what turns such a row into a file on the user's disk:

    1. catalog   Apple's software-update catalog names the newest full installer of a macOS major (fullinstaller.latest).
    2. download  the installer is downloaded from Apple and its size, digest and structure are checked (fullinstaller.fetch).
    3. extract   the wanted file is taken out of the installer's payload.
    4. signature a kext or program must be signed by Apple (codesign, anchor apple). A cache is checked by its header.
    5. arch      the file must hold x86_64 code. The macOS 27 binaries are arm64e only, so an Intel install takes the file
                 from the macOS 26 installer.

If any step fails the result says which one and names the fallback (for AppleRTC, our own NMXRTC); nothing is left in
the destination. The destination is written only after every check has passed.

The real download is large (about 18 GB) and runs only with --live. Everything the steps call is passed in, so the
tests run with fixtures and no network. The extract step walks the installer's real layout (package > SharedSupport.dmg > MobileAsset zip > restore
archives and system images). "Not in the payload" is only said after the control kext IOPCIFamily.kext was seen; otherwise
the answer is UNKNOWN. A file taken from an installer is verified by the package (Apple signature chain, optional
--pkg-sha256), not by its own signature. UNVERIFIED on the real 26.7.1 installer.

    python3 -m p1401.apple_fetch --live <item> <work folder> <destination folder> [major ...]
    python3 -m p1401.apple_fetch --list <InstallAssistant.pkg> <work folder>   (every kext path seen, with the control check)
    (the installer may be an InstallAssistant.pkg, an installer .app, a SharedSupport.dmg, or a restore image .ipsw; an .ipsw is
     accepted only by its published sha256, and an AEA-encrypted system image in it needs NMX_AEA_KEY)
    python3 -m p1401.apple_fetch --installer <InstallAssistant.pkg> <item> <work folder> <destination folder>

--installer uses an installer that is already on the disk: no catalog, no download. The extract step then reads the real
payload with Apple's own tools and no reader of ours: pkgutil --expand opens the package, hdiutil mounts its
SharedSupport.dmg read-only, and aa extract takes only the wanted path out of each payload chunk (a loose chunk, or a
member of the MobileAsset zip streamed through unzip -p, so no chunk is written out whole). The work folder must be on an
external volume and needs room for SharedSupport.dmg (about the size of the package). UNVERIFIED on a real installer.
"""
import hashlib
import os
import plistlib
import re
import shutil
import struct
import subprocess
import zipfile
import sys

from p1401 import fullinstaller

X86_64 = 0x01000007
ARM64 = 0x0100000C
ARM64E_SUBTYPE_MASK = 0xFF
CACHE_MAGIC = b"dyld_v1"

# item -> how it is found, checked and what stands in when Apple's copy cannot be had.
ITEMS = {
    "AppleRTC.kext": {"kind": "kext", "fallback": "NMXRTC.kext (build it and set NMX_OWN_RTC)",
                      # MEASURED 12-02 on Apple's real 26 BootKernelExtensions.kc: the installer's AppleRTC.kext has no executable and the
                      # fileset entry is not relinkable (0 imports, 0 external relocations, 383 undefined symbols; p1401/kc_fileset.py)
                      "unavailable": "Intel macOS 26 keeps AppleRTC's code only inside BootKernelExtensions.kc and that entry cannot be turned "
                                     "back into a kext (p1401/kc_fileset.py)"},
    "auxkcload": {"kind": "program", "fallback": "a loader of our own (not written yet)"},
    # Apple's DriverKit x86_64 cache lives in the Rosetta cryptex of the macOS 27 restore image (BuildManifest Cryptex1,RosettaOS);
    # the same file name also exists under /System/Library/dyld there, so "within" names the one wanted. MEASURED by hand on 26B123.
    "dyld_shared_cache_x86_64": {"kind": "cache", "fallback": None, "within": "DriverKit/System/Library/dyld/", "cryptex": "Cryptex1,RosettaOS",
                                 # Apple's own bytes for that restore image, measured: the file must start with this sha256.
                                 # Any other image is read but not pinned (the digest is printed so it can be pinned by build).
                                 "pin_by_build": {"UniversalMac_27.2_26B123_Restore.ipsw":
                                                  "8a18186c0b098bc8351c9a47b5cda0ddc4f10938766af454a1419dc04ac454d7"}},
    # The AppleALC audio option's AppleHDA: macOS 26 dropped it, macOS 15 still has it. UNVERIFIED until one real run: that the
    # 15 installer's payload holds it as a kext folder and that it passes the Apple-signature check (see apple_volume.py:
    # most Apple system kexts carry no per-file signature, only the sealed volume does).
    # On an Intel macOS 26 the kext binaries are not on disk: their code lives only in these kernel collections (Mach-O filesets).
    # p1401/kc_fileset.py reads one fileset entry out of them and reports whether it could be linked again.
    "BootKernelExtensions.kc": {"kind": "kc", "fallback": None},
    "SystemKernelExtensions.kc": {"kind": "kc", "fallback": None},
    "AppleHDA.kext": {"kind": "kext", "majors": (15,), "fallback": "the current OCLP path, or NMXAudio (the default)"},
}
DEFAULT_MAJORS = (26,)   # an Intel install takes it from the macOS 26 installer; 27's own binaries are arm64e only


class FetchStop(Exception):
    """One step failed. .step is catalog, download, extract, signature or arch."""

    def __init__(self, step, why):
        super().__init__(f"{step}: {why}")
        self.step = step
        self.why = why



def copy_plain(src, dst, *, follow_symlinks=True):
    """Bytes and permission bits only. shutil.copy2 also copies the BSD flags (chflags), and a file read off Apple's mounted
    cryptex carries flags an ordinary user may not set: the copy then raised PermissionError after the bytes were written,
    and the 27.2 IPSW run reported the found DriverKit cache as "could not be taken out of the zip" (12-03)."""
    shutil.copyfile(src, dst, follow_symlinks=follow_symlinks)
    shutil.copymode(src, dst, follow_symlinks=follow_symlinks)
    return dst


def copy_tree_plain(src, dst):
    """copytree without copystat: shutil.copytree sets every folder's flags too, which fails the same way as copy2 above.
    Symlinks stay symlinks; files and folders keep their permission bits."""
    os.makedirs(dst)
    shutil.copymode(src, dst)
    for root, dirs, files in os.walk(src):
        out = os.path.join(dst, os.path.relpath(root, src))
        for name in dirs + files:
            s_, d_ = os.path.join(root, name), os.path.join(out, name)
            if os.path.islink(s_):
                os.symlink(os.readlink(s_), d_)
            elif os.path.isdir(s_):
                os.mkdir(d_)
                shutil.copymode(s_, d_)
            else:
                copy_plain(s_, d_)
    return dst

def macho_archs(path):
    """CPU types in a Mach-O file, thin or universal: a set of 'x86_64' / 'arm64' / 'other'. Empty when it is not one."""
    with open(path, "rb") as fh:
        head = fh.read(4096)
    names = {X86_64: "x86_64", ARM64: "arm64"}
    if head[:4] in (b"\xcf\xfa\xed\xfe",):
        return {names.get(int.from_bytes(head[4:8], "little"), "other")}
    if head[:4] == b"\xca\xfe\xba\xbe":
        n = int.from_bytes(head[4:8], "big")
        if not 0 < n < 16:
            return set()
        return {names.get(int.from_bytes(head[8 + 20 * i:12 + 20 * i], "big"), "other") for i in range(n)}
    return set()


def apple_signed(path, run=subprocess.run):
    """(True, "") when codesign says the file is signed by Apple itself (its chain ends at Apple's root); otherwise
    (False, why). A machine without codesign cannot verify, which is a refusal and not a pass."""
    try:
        r = run(["/usr/bin/codesign", "--verify", "--strict", "-R=anchor apple", path], capture_output=True, text=True, timeout=120)
    except (OSError, subprocess.SubprocessError) as error:
        return False, f"codesign could not run ({type(error).__name__})"
    if r.returncode != 0:
        return False, (r.stderr or "codesign refused it").strip().splitlines()[-1][:200]
    return True, ""


# Restore images Apple publishes whose sha256 our lay-down already verifies before use (tools: kit/laydown/lay-down-27.sh).
KNOWN_IPSW_SHA256 = {"UniversalMac_27.2_26B123_Restore.ipsw": "6613b34e8589db2202a01ec37a2648afb141ece13428175183f8f3e38438534f"}


def package_provenance(pkg, pinned_sha256=None, run=subprocess.run):
    """(True, "") when the installer package itself is Apple's: pkgutil says its signature chain ends at Apple Root CA and,
    when a sha256 is pinned, the file's digest equals it. Apple's system kexts carry no signature of their own (only the
    sealed system volume does), so for a file taken out of an installer the package is what is verified, not the file.
    An installer .app is verified with codesign (chain must end at Apple Root CA). A bare SharedSupport.dmg has no
    signature to read, so it is accepted only when its sha256 is pinned and matches."""
    if os.path.isdir(pkg):
        try:
            v = run(["/usr/bin/codesign", "--verify", "--strict", pkg], capture_output=True, text=True, timeout=600)
            d = run(["/usr/bin/codesign", "-dvv", pkg], capture_output=True, text=True, timeout=600)
        except (OSError, subprocess.SubprocessError) as error:
            return False, f"codesign could not run ({type(error).__name__})"
        if v.returncode != 0 or "Apple Root CA" not in ((d.stdout or "") + (d.stderr or "")):
            return False, "the installer app's signature does not verify to Apple Root CA"
        return True, ""
    if pkg.endswith(".ipsw"):
        pinned_sha256 = pinned_sha256 or KNOWN_IPSW_SHA256.get(os.path.basename(pkg))
        if not pinned_sha256:
            return False, "a restore image (.ipsw) is accepted only with its published sha256: pass --pkg-sha256 (or use a known name)"
        h = hashlib.sha256()
        with open(pkg, "rb") as fh:
            for block in iter(lambda: fh.read(8 << 20), b""):
                h.update(block)
        if h.hexdigest() != pinned_sha256.lower():
            return False, f"the restore image sha256 {h.hexdigest()[:16]}... is not the pinned {pinned_sha256[:16]}..."
        return True, ""
    if not pkg.endswith((".pkg", ".app")) and pkg.endswith(".dmg") and not pinned_sha256:
        return False, "a bare disk image carries no signature to check: pass --pkg-sha256 with Apple's published digest"
    if pkg.endswith(".dmg"):
        h = hashlib.sha256()
        with open(pkg, "rb") as fh:
            for block in iter(lambda: fh.read(8 << 20), b""):
                h.update(block)
        if h.hexdigest() != pinned_sha256.lower():
            return False, f"the image sha256 {h.hexdigest()[:16]}... is not the pinned {pinned_sha256[:16]}..."
        return True, ""
    try:
        r = run(["/usr/sbin/pkgutil", "--check-signature", pkg], capture_output=True, text=True, timeout=600)
    except (OSError, subprocess.SubprocessError) as error:
        return False, f"pkgutil could not run ({type(error).__name__})"
    if r.returncode != 0 or "Apple Root CA" not in (r.stdout or ""):
        return False, "the package's signature chain does not end at Apple Root CA"
    if pinned_sha256:
        h = hashlib.sha256()
        with open(pkg, "rb") as fh:
            for block in iter(lambda: fh.read(8 << 20), b""):
                h.update(block)
        if h.hexdigest() != pinned_sha256.lower():
            return False, f"the package sha256 {h.hexdigest()[:16]}... is not the pinned {pinned_sha256[:16]}..."
    return True, ""


def _executable(kext):
    with open(os.path.join(kext, "Contents", "Info.plist"), "rb") as fh:
        exe = plistlib.load(fh).get("CFBundleExecutable") or ""
    if not exe or os.sep in exe:
        raise FetchStop("extract", f"{os.path.basename(kext)} names no usable executable")
    return os.path.join(kext, "Contents", "MacOS", exe)


def find_in_tree(root, name, within=None):
    """Default extract: the first file or folder called `name` in an expanded installer tree, or None. With `within`, only one
    whose path under root contains that text (a name that exists in several places, such as the dyld cache)."""
    for here, dirs, files in os.walk(root):
        for n in dirs + files:
            if n == name:
                full = os.path.join(here, n)
                if within is None or within in os.path.relpath(full, root) + "/" or within in os.path.relpath(here, root) + "/":
                    return full
    return None


def item_regex(item):
    """The extended regular expression aa -include-regex takes for one item: the item as a whole path component."""
    if item not in ITEMS:
        raise FetchStop("item", f"{item!r} is not one of {sorted(ITEMS)}")
    return "(^|/)" + item.replace(".", r"\.") + "(/|$)"


CONTROL = "IOPCIFamily.kext"   # in every macOS system image: once it has been seen, the reader can see system files
CHUNK_NAME = re.compile(r"(^|/)payload\.\d+$")
AAR_SUFFIXES = (".aar", ".aa", ".yaa")
MAX_DEPTH = 4           # containers inside containers: package > SharedSupport.dmg > zip > image > cryptex image
MAX_INVENTORY = 900     # characters of "what the reader saw" carried in a failure message


def _run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, **kw)


def require_external(work):
    """The work folder of an installer read must be on an external volume: SharedSupport.dmg alone is about 14 GB."""
    if not os.path.abspath(work).startswith("/Volumes/"):
        raise FetchStop("extract", f"the work folder {work} is not on an external volume (/Volumes/...); "
                                   "the internal disk is kept free")


def both_regex(item):
    """aa -include-regex for the wanted item and for the control kext, each as a whole path component."""
    return "(^|/)(" + "|".join(n.replace(".", r"\.") for n in (item, CONTROL)) + ")(/|$)"


def aa_extract(source, stage, regex, run=_run):
    """Takes only the entries matching regex out of one archive into stage. source is ("file", path) or
    ("zip", zip path, member). Returns "" or why it failed."""
    if source[0] == "file":
        r = run(["/usr/bin/aa", "extract", "-i", source[1], "-d", stage, "-include-regex", regex])
    else:
        r = run(["/bin/bash", "-c", 'set -o pipefail; /usr/bin/unzip -p "$1" "$2" | /usr/bin/aa extract -d "$3" -include-regex "$4"',
                 "bash", source[1], source[2], stage, regex])
    return "" if r.returncode == 0 else ((r.stderr or "aa failed").strip().splitlines() or ["aa failed"])[-1][:160]


def find_kext(root, name, limit=400000):
    """A folder called `name` under root, looking in the places kexts live first and then anywhere (bounded); app and
    framework bundles are not entered. None when it is not there."""
    for sub in ("System/Library/Extensions", "Library/Extensions", "System/Library/DriverExtensions"):
        top = os.path.join(root, sub)
        if os.path.isdir(os.path.join(top, name)):
            return os.path.join(top, name)
    seen = 0
    for here, dirs, files in os.walk(root):
        seen += len(dirs) + len(files)
        if name in dirs:
            return os.path.join(here, name)
        if name in files:
            return os.path.join(here, name)
        dirs[:] = [d for d in dirs if not d.endswith((".app", ".framework", ".kext", ".bundle"))]
        if seen > limit:
            break
    return None


MAGICS = {b"AEA1": "AEA1 (encrypted Apple Archive)", b"AA01": "AA01 (Apple Archive)", b"YAA1": "YAA1 (Apple Archive)",
          b"pbzx": "pbzx (parallel xz)", b"koly": "koly", b"PK\x03\x04": "zip", b"xar!": "xar"}
SHORT_MAGICS = ((b"\xfd7zXZ\x00", "xz"), (b"\x1f\x8b", "gzip"), (b"BZh", "bzip2"), (b"bplist", "binary plist"),
                (b"<?xml", "xml plist"), (b"\x28\xb5\x2f\xfd", "zstd"), (b"\x00\x00\x00\x00\x00\x00\x00\x00", "eight zero bytes"))
KEEP_WORK_ENV = "NMX_KEEP_WORK"   # set to 1: leave the expanded package in the work folder when a read fails, for inspection
AEA_KEY_ENV = "NMX_AEA_KEY"   # base64 key for `aea decrypt -key-value`; the asset's own key, supplied by the caller


def sniff(path, member=None):
    """The first bytes of a file or of a zip member, named when known: what an unreadable container actually is."""
    try:
        if member is None:
            with open(path, "rb") as fh:
                head = fh.read(8)
        else:
            with zipfile.ZipFile(path) as zf, zf.open(member) as fh:
                head = fh.read(8)
    except (OSError, zipfile.BadZipFile, KeyError):
        return "unreadable"
    if MAGICS.get(head[:4]):
        return MAGICS[head[:4]]
    for prefix, name in SHORT_MAGICS:
        if head.startswith(prefix):
            return name
    if head[:1] == b"\x30" and len(head) > 1 and head[1] in (0x80, 0x81, 0x82, 0x83, 0x84):
        return "DER (an IMG4 / im4p / ASN.1 container)"
    return head[:8].hex()


class Reader:
    """Walks an installer the way it is really laid out: the package holds SharedSupport.dmg, which holds a MobileAsset zip,
    which holds the restore payload (archives, payload chunks and system images). Every folder, mounted image and extracted
    archive is looked at for the wanted item AND for a control kext that is certainly there; a "not in the installer" answer
    is only allowed after the control has been seen, and otherwise the result is UNKNOWN."""

    def __init__(self, item, stage, work, run, listing=False):
        self.item, self.stage, self.work, self.run = item, stage, work, run
        self.detach_cmd = {}     # mount folder -> the command that releases it (whole-disk detach for the -nomount route)
        self.listing = listing   # census mode: record every kext path seen, extract nothing, never stop early
        self.kexts = []          # (container label, path of the kext inside it) in listing mode
        self.regex = both_regex(item) if item else ""
        self.found = None
        self.control = ""        # where the control kext was seen
        self.inventory = []      # what each container held, for a failure message
        self.chunk_stats = {}    # magic name -> [read and matched, read and empty, not read]: no chunk is ever silent
        self.read = 0            # archives and images that were opened
        self._n = 0

    def say(self, text):
        self.inventory.append(text)

    def flush_chunks(self, label):
        """One line on every chunk or archive read since the last flush: by magic bytes, how many held a wanted entry, how many
        were read and held none, and how many could not be read at all."""
        if self.chunk_stats:
            self.say(f"{label}: archives by magic: " + "; ".join(
                f"{k} x{sum(v)} (matched {v[0]}, read but held none {v[1]}, not read {v[2]})" for k, v in sorted(self.chunk_stats.items())))
            self.chunk_stats = {}

    def list_tree(self, tree, label):
        for here, dirs, _files in os.walk(tree):
            for d in list(dirs):
                if d.endswith(".kext"):
                    self.kexts.append((label, os.path.relpath(os.path.join(here, d), tree)))
                    dirs.remove(d)          # a kext's PlugIns are listed with it, not as separate entries
            if len(self.kexts) > 20000:
                break
        if not self.control and any(os.path.basename(p) == CONTROL for _l, p in self.kexts):
            self.control = label

    def look(self, tree, label):
        if self.listing:
            self.list_tree(tree, label)
            return
        if self.found is None:
            hit = find_kext(tree, self.item) if self.item.endswith(".kext") else find_in_tree(tree, self.item, ITEMS.get(self.item, {}).get("within"))
            if hit:
                if os.path.commonpath([hit, self.stage]) != self.stage:
                    # inside a mounted image or the expanded package: copied out before the mount goes away
                    keep = os.path.join(self.stage, "_found", self.item)
                    shutil.rmtree(keep, ignore_errors=True)
                    os.makedirs(os.path.dirname(keep), exist_ok=True)
                    if os.path.isdir(hit):
                        copy_tree_plain(hit, keep)
                    else:
                        copy_plain(hit, keep)
                    hit = keep
                self.found = hit
        if not self.control and find_kext(tree, CONTROL):
            self.control = label

    def list_archive(self, source, label):
        """aa list: the entry names of one archive, no extraction. Only the top of each .kext path is kept."""
        if source[0] == "file":
            r = self.run(["/usr/bin/aa", "list", "-i", source[1]])
        else:
            r = self.run(["/bin/bash", "-c", 'set -o pipefail; /usr/bin/unzip -p "$1" "$2" | /usr/bin/aa list', "bash", source[1], source[2]])
        if r.returncode != 0:
            self.say(f"{label}: not listed ({((r.stderr or 'aa failed').strip().splitlines() or ['aa failed'])[-1][:100]})")
            return
        seen = set()
        for line in (r.stdout or "").splitlines():
            path = line.split("\t")[-1].strip()
            if ".kext" not in path:
                continue
            top = path[:path.index(".kext") + 5].lstrip("./")
            if top not in seen:
                seen.add(top)
                self.kexts.append((label, top))
        if not self.control and any(os.path.basename(p) == CONTROL for _l, p in self.kexts):
            self.control = label

    def archive(self, source, label):
        if self.listing:
            self.read += 1
            self.list_archive(source, label)
            return
        self.read += 1
        kind = sniff(source[1]) if source[0] == "file" else sniff(source[1], source[2])
        stat = self.chunk_stats.setdefault(kind, [0, 0, 0])      # [read and held a wanted entry, read but held none, not read]
        why = aa_extract(source, self.stage, self.regex, self.run)
        if why:
            stat[2] += 1
            self.say(f"{label}: not read [{kind}] ({why})")
            return
        had_control = bool(self.control)
        self.look(self.stage, label)
        stat[0 if (self.found is not None or (self.control and not had_control)) else 1] += 1

    def file_facts(self, path):
        """Mode, owner, size, magic and extended attributes of a file: what a refused mount needs to be diagnosed."""
        try:
            st = os.stat(path)
            facts = f"mode {st.st_mode & 0o7777:04o} uid {st.st_uid} size {st.st_size}"
        except OSError as error:
            return f"stat failed ({type(error).__name__})"
        x = self.run(["/usr/bin/xattr", "-l", path])
        names = sorted({ln.split(":")[0] for ln in (x.stdout or "").splitlines() if ln and not ln[0].isspace() and ":" in ln})
        return f"{facts} magic {sniff(path)} xattrs {','.join(names) or 'none'}"

    def attach_once(self, path, mnt):
        """(mount folder or None, error text): -mountpoint first, then hdiutil's own mount folder."""
        a = self.run(["/usr/bin/hdiutil", "attach", "-readonly", "-nobrowse", "-noverify", "-mountpoint", mnt, path])
        if a.returncode == 0:
            return mnt, ""
        first = (a.stderr or a.stdout or "").strip()[:300] or "no message"
        a = self.run(["/usr/bin/hdiutil", "attach", "-readonly", "-nobrowse", "-mountrandom", self.work, "-plist", path])
        if a.returncode != 0:
            return None, f"{first}; retry: {(a.stderr or a.stdout or '').strip()[:300] or 'no message'}"
        m = re.findall(r"<key>mount-point</key>\s*<string>([^<]+)</string>", a.stdout or "")
        return (m[-1], "") if m else (None, "mounted but no mount point in hdiutil's answer")

    def attach_tmp(self, path):
        """The form that works on images the other ones are refused (Permission denied): `hdiutil attach -readonly -nobrowse
        -noverify -mountrandom /tmp`, mounted under /tmp and not under the work folder (an external volume). Returns (mount
        folder or None, error text)."""
        a = self.run(["/usr/bin/hdiutil", "attach", "-readonly", "-nobrowse", "-noverify", "-mountrandom", "/tmp", "-plist", path])
        if a.returncode != 0:
            return None, "-mountrandom /tmp: " + ((a.stderr or a.stdout or "").strip()[:200] or "no message")
        m = re.findall(r"<key>mount-point</key>\s*<string>([^<]+)</string>", a.stdout or "")
        return (m[-1], "") if m else (None, "-mountrandom /tmp: mounted but no mount point in hdiutil's answer")

    def attach_nomount(self, path):
        """The route that works on images plain `hdiutil attach` refuses with Permission denied: attach with -nomount, then
        `diskutil mount readOnly` on the data slice. Returns (mount folder or None, error text); the whole-disk detach command
        is kept in self.detach_cmd[mount folder]."""
        a = self.run(["/usr/bin/hdiutil", "attach", "-readonly", "-nobrowse", "-noverify", "-nomount", "-plist", path])
        if a.returncode != 0:
            return None, "-nomount: " + ((a.stderr or a.stdout or "").strip()[:200] or "no message")
        try:
            ents = plistlib.loads((a.stdout or "").encode()).get("system-entities", [])
        except Exception as error:   # noqa: BLE001 - any parse failure is reported, not guessed around
            return None, f"-nomount: answer not readable ({type(error).__name__})"
        devs = [e.get("dev-entry", "") for e in ents]
        whole = next((d for d in devs if d and not re.search(r"s\d+$", d)), "")
        slices = [e for e in ents if re.search(r"s\d+$", e.get("dev-entry", ""))]
        data = [e["dev-entry"] for e in slices if str(e.get("content-hint", "")).startswith(("Apple_HFS", "Apple_APFS", "Apple_HFSX"))]
        detach = ["/usr/bin/hdiutil", "detach", whole or (devs[0] if devs else path)]
        if not data:
            self.run(detach)
            return None, f"-nomount: no HFS or APFS slice among {', '.join(str(e.get('content-hint', '?')) for e in slices) or 'none'}"
        for dev in data:
            m = self.run(["/usr/sbin/diskutil", "mount", "readOnly", dev])
            if m.returncode != 0:
                continue
            info = self.run(["/usr/sbin/diskutil", "info", "-plist", dev])
            try:
                mp = plistlib.loads((info.stdout or "").encode()).get("MountPoint", "")
            except Exception:   # noqa: BLE001
                mp = ""
            if mp:
                self.detach_cmd[mp] = detach
                return mp, ""
        self.run(detach)
        return None, f"-nomount: diskutil could not mount {', '.join(data)} read-only"

    def image(self, dmg, depth, label):
        """Mounts a disk image read-only and searches it. A refused mount is retried in two more ways: as the same file with
        owner-read set and its extended attributes cleared, then as a fresh copy this process owns (when there is room)."""
        self.read += 1
        self._n += 1
        mnt = os.path.join(self.work, f"mnt{self._n}")
        os.makedirs(mnt, exist_ok=True)
        facts = self.file_facts(dmg)
        copy, tried, errors, mounted = "", [], [], None

        def rung(name, fn, *args):
            nonlocal mounted
            if mounted:
                return
            tried.append(name)
            mounted, why = fn(*args)
            if not mounted:
                errors.append(f"{name}: {why}")

        rung("-mountrandom /tmp", self.attach_tmp, dmg)
        rung("as is", self.attach_once, dmg, mnt)
        rung("-nomount + diskutil mount readOnly", self.attach_nomount, dmg)
        if not mounted:
            try:
                os.chmod(dmg, (os.stat(dmg).st_mode & 0o7777) | 0o600)
            except OSError:
                pass
            self.run(["/usr/bin/xattr", "-c", dmg])
            rung("owner-read set and xattrs cleared", self.attach_once, dmg, mnt)
        if not mounted:
            size = os.path.getsize(dmg) if os.path.exists(dmg) else 0
            if shutil.disk_usage(self.work).free < size * 1.05:
                errors.append(f"fresh copy: no room ({size >> 20} MiB)")
            else:
                copy = os.path.join(self.work, f"img{self._n}.dmg")
                try:
                    shutil.copyfile(dmg, copy)
                    rung("fresh copy", self.attach_once, copy, mnt)
                    rung("fresh copy, -nomount", self.attach_nomount, copy)
                except OSError as error:
                    errors.append(f"fresh copy failed ({type(error).__name__})")
        if not mounted:
            self.say(f"{label}: could not be mounted [{facts}] (tried {', '.join(tried)}; {' | '.join(errors)[:900]})")
            if copy and os.path.exists(copy):
                os.remove(copy)
            return
        if len(tried) > 1:
            self.say(f"{label}: mounted only after {tried[-1]} ({' | '.join(errors)[:200]})")
        try:
            self.look(mounted, label)
            self.scan_dir(mounted, depth + 1, label)
        finally:
            self.run(self.detach_cmd.pop(mounted, ["/usr/bin/hdiutil", "detach", mounted, "-force"]))
            if copy and os.path.exists(copy):
                os.remove(copy)

    def scan_zip(self, path, depth, label):
        try:
            with zipfile.ZipFile(path) as zf:
                infos = [(i.filename, i.file_size) for i in zf.infolist() if not i.filename.endswith("/")]
        except (OSError, zipfile.BadZipFile) as error:
            self.say(f"{label}: not a readable zip ({type(error).__name__})")
            return
        kinds = {}
        for name, _size in infos:
            ext = "payload.N" if CHUNK_NAME.search(name) else os.path.splitext(name)[1].lower() or "(none)"
            kinds[ext] = kinds.get(ext, 0) + 1
        self.say(f"{label}: {len(infos)} members " + ", ".join(f"{k} x{v}" for k, v in sorted(kinds.items(), key=lambda kv: -kv[1])[:6]))
        chunks = [n for n, _s in infos if CHUNK_NAME.search(n) or n.endswith(AAR_SUFFIXES)]
        images = sorted(((s, n) for n, s in infos if n.endswith((".dmg", ".dmg.aea"))))
        before = len(self.inventory)
        for n in chunks:
            if self.found is not None:
                return
            self.archive(("zip", path, n), f"{label}:{os.path.basename(n)}")
        self.flush_chunks(label)
        if len(chunks) > 1 and self.found is None and not self.listing:
            self.archive_set(path, sorted(c for c in chunks if CHUNK_NAME.search(c)), label, before)
        if depth >= MAX_DEPTH:
            return
        named = self.manifest_members(path, label)
        # the image the manifest names for this item is tried first, then every other .dmg member, smallest first
        images = sorted(images, key=lambda sn: (sn[1] not in named, sn[0]))
        for size, n in images:
            if self.found is not None:
                return
            if shutil.disk_usage(self.work).free < size * 1.05:
                self.say(f"{label}:{n}: {size >> 20} MiB image skipped, not enough free space in the work folder")
                continue
            self._n += 1
            tmp = os.path.join(self.work, f"nested{self._n}.dmg")
            try:
                with zipfile.ZipFile(path) as zf, zf.open(n) as src, open(tmp, "wb") as dst:
                    shutil.copyfileobj(src, dst, 8 << 20)
                tmp = self.decrypt_if_aea(tmp, f"{label}:{os.path.basename(n)}")
                if tmp:
                    self.image(tmp, depth, f"{label}:{os.path.basename(n)}")
            except (OSError, zipfile.BadZipFile) as error:
                self.say(f"{label}:{n}: could not be taken out of the zip or read ({type(error).__name__}: {error})")
            finally:
                for left in (os.path.join(self.work, f"nested{self._n}.dmg"), os.path.join(self.work, f"nested{self._n}.dec.dmg")):
                    if os.path.exists(left):
                        os.remove(left)

    def manifest_members(self, path, label):
        """Zip member names the BuildManifest gives to the item's cryptex (ITEMS[item]["cryptex"], e.g. Cryptex1,RosettaOS), as a
        set. Says what it found; an unreadable manifest only loses the ordering, every .dmg member is still tried."""
        key = ITEMS.get(self.item, {}).get("cryptex")
        if not key:
            return set()
        try:
            with zipfile.ZipFile(path) as zf:
                manifest = plistlib.loads(zf.read("BuildManifest.plist"))
        except (OSError, KeyError, zipfile.BadZipFile, ValueError, plistlib.InvalidFileException) as error:
            self.say(f"{label}: BuildManifest.plist not read for {key} ({type(error).__name__}); every image member is tried")
            return set()
        names = set()
        for ident in manifest.get("BuildIdentities", []):
            info = (ident.get("Manifest", {}).get(key) or {}).get("Info", {})
            if info.get("Path"):
                names.add(info["Path"])
        self.say(f"{label}: BuildManifest {key} = {', '.join(sorted(names)) or 'not listed'}")
        return names

    def decrypt_if_aea(self, path, label):
        """The path of a readable image: the file itself, or (for an AEA1 encrypted archive) its `aea decrypt` output when a key
        was supplied in NMX_AEA_KEY. Returns None, with what is needed said, when it stays encrypted."""
        kind = sniff(path)
        if not kind.startswith("AEA1"):
            return path
        key = os.environ.get(AEA_KEY_ENV, "")
        if not key:
            self.say(f"{label}: {kind}; needs a key. Set {AEA_KEY_ENV}=<base64 key from the asset's metadata> to decrypt it with `aea decrypt`")
            return None
        out = path[:-4] + ".dec.dmg" if path.endswith(".dmg") else path + ".dec.dmg"
        r = self.run(["/usr/bin/aea", "decrypt", "-i", path, "-o", out, "-key-value", "base64:" + key])
        if r.returncode != 0:
            self.say(f"{label}: aea decrypt failed ({((r.stderr or '').strip().splitlines() or ['no message'])[-1][:120]})")
            return None
        return out

    def archive_set(self, zip_path, members, label, before):
        """payload.000, payload.001, ... read as ONE stream (a split archive): only tried when the chunks alone were not readable."""
        if len(self.inventory) == before:
            return                     # the chunks read on their own
        self.read += 1
        r = self.run(["/bin/bash", "-c", 'set -o pipefail; z="$1"; d="$2"; rx="$3"; shift 3; /usr/bin/unzip -p "$z" "$@" | /usr/bin/aa extract -d "$d" -include-regex "$rx"',
                      "bash", zip_path, self.stage, self.regex] + members)
        if r.returncode != 0:
            self.say(f"{label}: the {len(members)} chunks as one stream were not read either ({((r.stderr or 'aa failed').strip().splitlines() or ['aa failed'])[-1][:100]})")
            return
        self.look(self.stage, label + ":payload-set")

    def scan_dir(self, root, depth, label):
        """Containers under a folder, to a bounded depth and size: dmg images, zips, archives and payload chunks."""
        base, counted, names = root.rstrip("/").count("/"), 0, []
        for here, dirs, files in os.walk(root):
            if here.count("/") - base >= 4:
                dirs[:] = []
            counted += len(files)
            if counted > 20000:
                self.say(f"{label}: more than 20000 files, the rest were not searched for archives")
                break
            for f in sorted(files):
                full = os.path.join(here, f)
                rel = os.path.relpath(full, root)
                if self.found is not None:
                    return
                if CHUNK_NAME.search(f) or f.endswith(AAR_SUFFIXES):
                    self.archive(("file", full), f"{label}:{rel}")
                elif f.endswith(".zip") and depth < MAX_DEPTH:
                    self.scan_zip(full, depth + 1, f"{label}:{rel}")
                elif f.endswith((".dmg", ".dmg.aea")) and depth < MAX_DEPTH:
                    usable = self.decrypt_if_aea(full, f"{label}:{rel}")
                    if usable:
                        self.image(usable, depth + 1, f"{label}:{rel}")
                elif len(names) < 8 and not f.startswith("."):
                    names.append(rel)
        self.flush_chunks(label)
        if names:
            self.say(f"{label}: other files {', '.join(names)}")


def extract_from_roots(roots, item, stage, run=_run, work=None):
    """The wanted item out of the folders (an expanded package, mounted images). Returns (path or None, the Reader, which
    holds what was seen: .inventory, .read, .control)."""
    os.makedirs(stage, exist_ok=True)
    reader = Reader(item, stage, work or os.path.dirname(stage), run)
    for root in roots:
        reader.look(root, os.path.basename(root))
        reader.scan_dir(root, 0, os.path.basename(root) or "root")
        if reader.found:
            break
    return reader.found, reader


def open_source(src, work, reader, run):
    """Points the reader at an installer, whichever form it is in: an InstallAssistant.pkg (expanded with pkgutil), an
    installer .app (its Contents/SharedSupport folder is read in place) or a bare SharedSupport.dmg. Returns the folder
    to remove afterwards or None. Raises FetchStop("extract") when it cannot be opened."""
    expanded = os.path.join(work, "expanded")
    shutil.rmtree(expanded, ignore_errors=True)
    if os.path.isdir(src):
        ss = os.path.join(src, "Contents", "SharedSupport")
        if not os.path.isdir(ss):
            raise FetchStop("extract", f"{src} has no Contents/SharedSupport folder: not an installer app")
        reader.look(ss, "app")
        reader.scan_dir(ss, 0, "app")
        return None
    if src.endswith(".dmg"):
        reader.image(src, 1, os.path.basename(src))
        return None
    if src.endswith(".ipsw"):
        reader.scan_zip(src, 0, os.path.basename(src))      # a restore image is a zip: manifest, system dmg(.aea), cryptex dmgs
        return None
    r = run(["/usr/sbin/pkgutil", "--expand", src, expanded])
    if r.returncode != 0:
        raise FetchStop("extract", "pkgutil could not open the package: " + ((r.stderr or "").strip()[:160] or "no message"))
    reader.look(expanded, "expanded")
    reader.scan_dir(expanded, 0, "expanded")
    return expanded


def list_installer(pkg, work, run=_run):
    """AF4 census, one run per installer: every kext path the reader can see in the package, with the control check.
    Returns {"kexts": [(container, path)], "control": container or "", "read": n, "inventory": [...]}. Raises
    FetchStop("extract") only when the package cannot be opened. Mounts are detached and the expanded copy removed."""
    require_external(work)
    os.makedirs(work, exist_ok=True)
    reader = Reader("", os.path.join(work, "stage"), work, run, listing=True)
    expanded = open_source(pkg, work, reader, run)
    try:
        return {"kexts": reader.kexts, "control": reader.control, "read": reader.read, "inventory": reader.inventory}
    finally:
        if expanded and not os.environ.get(KEEP_WORK_ENV):
            shutil.rmtree(expanded, ignore_errors=True)


def render_listing(res):
    """The text --list prints: a verdict line first (control seen or UNKNOWN), then one `container<TAB>path` per kext."""
    head = (f"control {CONTROL} seen in {res['control']}; {len(res['kexts'])} kext path(s), {res['read']} archive(s) or image(s) read"
            if res["control"] else
            f"UNKNOWN: the control {CONTROL} was not seen, so this list may be incomplete ({len(res['kexts'])} kext path(s), "
            f"{res['read']} archive(s) or image(s) read). Saw: {'; '.join(res['inventory'])[:MAX_INVENTORY] or 'nothing'}")
    return "\n".join([head] + [f"{c}\t{p}" for c, p in res["kexts"]])


def installer_extract(pkg, item, work, run=_run):
    """Opens an installer package that is already on the disk and returns the wanted item, extracted into work/stage.
    Raises FetchStop("extract"). Mounts are always detached and the expanded copy is removed. "Not in the installer" is
    only said after the control kext was seen; otherwise the message starts with UNKNOWN and lists what was seen."""
    require_external(work)
    item_regex(item)
    os.makedirs(work, exist_ok=True)
    need = int(os.path.getsize(pkg) * 1.05) if os.path.isfile(pkg) and not pkg.endswith((".dmg", ".ipsw")) else 0
    free = shutil.disk_usage(work).free
    if free < need:
        raise FetchStop("extract", f"{work} has {free // (1 << 30)} GiB free and expanding the package needs about "
                                   f"{need // (1 << 30)} GiB")
    stage = os.path.join(work, "stage")
    shutil.rmtree(stage, ignore_errors=True)
    os.makedirs(stage, exist_ok=True)
    reader = Reader(item, stage, work, run)
    expanded = open_source(pkg, work, reader, run)
    try:
        found = reader.found
        if found:
            return found
        seen = "; ".join(reader.inventory)[:MAX_INVENTORY] or "nothing"
        head = f"{reader.read} archive(s) or image(s) read"
        if reader.control:
            raise FetchStop("extract", f"{item} is not in the installer's payload ({head}; the control {CONTROL} was found in "
                                       f"{reader.control}). Saw: {seen}")
        raise FetchStop("extract", f"UNKNOWN whether {item} is in the installer: the reader could not see the system files "
                                   f"({head}; even the control {CONTROL} was not found). Saw: {seen}")
    finally:
        if expanded and not os.environ.get(KEEP_WORK_ENV):
            shutil.rmtree(expanded, ignore_errors=True)


def check(item, found, verify=apple_signed, archs=macho_archs):
    """Runs the signature and arch steps on an extracted file or kext. Raises FetchStop."""
    kind = ITEMS[item]["kind"]
    if kind == "cache":
        with open(found, "rb") as fh:
            head = fh.read(32)
        if head[:7] != CACHE_MAGIC or b"x86_64" not in head:
            raise FetchStop("arch", "not an x86_64 dyld shared cache")
        return found
    if kind == "kc":
        with open(found, "rb") as fh:
            head = fh.read(16)
        if len(head) < 16 or head[:4] != b"\xcf\xfa\xed\xfe":
            raise FetchStop("arch", f"{item} is not a 64-bit Mach-O")
        cpu, _sub, ftype = struct.unpack("<III", head[4:16])
        if cpu != X86_64 or ftype != 0xC:
            raise FetchStop("arch", f"{item} is cpu {cpu:#x} filetype {ftype:#x}, not an x86_64 kernel collection (MH_FILESET)")
        if verify is not apple_signed:            # an installer file: the package is what is verified (a collection has no codesign of its own)
            ok, why = verify(found)
            if not ok:
                raise FetchStop("signature", f"{item} did not come from an Apple-signed package ({why})")
        return found
    target = _executable(found) if kind == "kext" else found
    if not os.path.isfile(target):
        raise FetchStop("extract", f"{item} has no executable at {os.path.relpath(target, os.path.dirname(found))}")
    ok, why = verify(found if kind == "kext" else target)
    if not ok:
        raise FetchStop("signature", f"{item} is not signed by Apple ({why})")
    have = archs(target)
    if "x86_64" not in have:
        raise FetchStop("arch", f"{item} holds {'/'.join(sorted(have)) or 'no Mach-O code'}, no x86_64")
    return target


def fetch_item(item, work, dest, majors=None, latest=fullinstaller.latest, download=fullinstaller.fetch,
               extract=find_in_tree, verify=apple_signed, archs=macho_archs, expand=None, installer=None, run=_run,
               pinned_sha256=None):
    """Gets `item` from Apple's installer for the first of `majors` that has a good copy. Returns
    {"ok", "path", "sha256", "major", "version"} or {"ok": False, "step", "why", "fallback", "tried"}; never raises on a
    failed step. `expand(pkg, folder)` turns the downloaded package into a tree `extract(tree, name)` can search."""
    if item not in ITEMS:
        return {"ok": False, "step": "item", "why": f"{item!r} is not one of {sorted(ITEMS)}", "fallback": None, "tried": []}
    if ITEMS[item].get("unavailable") and not majors and not installer:
        # known not to work: no catalog read, no 17 GB download. An explicit major or installer still runs (for research).
        return {"ok": False, "step": "unavailable", "why": ITEMS[item]["unavailable"], "fallback": ITEMS[item]["fallback"],
                "tried": []}
    majors = majors or ITEMS[item].get("majors", DEFAULT_MAJORS)
    tried = []
    if installer:
        # An installer already on the disk: no catalog, no download, and Apple's own tools read the payload.
        majors = (f"installer {os.path.basename(installer)}",)
        latest = lambda _m: {"version": os.path.basename(installer)}  # noqa: E731
        download = lambda _p, _f: installer  # noqa: E731
        expand = None
        extract = lambda pkg, name: installer_extract(pkg, name, work, run)  # noqa: E731
        if verify is apple_signed:
            # the file is verified by where it came from: Apple's own package (signature chain, optional pinned sha256)
            verify = lambda _path: package_provenance(installer, pinned_sha256)  # noqa: E731
    for major in majors:
        try:
            try:
                product = latest(major)
            except (fullinstaller.FullInstallerError, OSError) as error:
                raise FetchStop("catalog", str(error)) from None
            try:
                pkg = download(product, os.path.join(work, f"dl{major}"))
            except (fullinstaller.FullInstallerError, OSError) as error:
                raise FetchStop("download", str(error)) from None
            tree = os.path.join(work, f"tree{major}")
            try:
                if expand:
                    expand(pkg, tree)
                found = extract(tree if expand else pkg, item)
            except OSError as error:
                raise FetchStop("extract", f"{type(error).__name__}: {error}") from None
            if not found:
                raise FetchStop("extract", f"{item} is not in macOS {major}'s installer payload")
            target = check(item, found, verify, archs)
            pins = ITEMS[item].get("pin_by_build", {})
            if installer and os.path.basename(installer) in pins and os.path.isfile(target):
                with open(target, "rb") as fh:
                    got = hashlib.sha256(fh.read()).hexdigest()
                if got != pins[os.path.basename(installer)] and not (len(pins[os.path.basename(installer)]) < 64 and got.startswith(pins[os.path.basename(installer)])):
                    raise FetchStop("signature", f"{item} sha256 {got[:20]} is not the pinned Apple build {pins[os.path.basename(installer)][:20]}")
        except FetchStop as stop:
            tried.append({"major": major, "step": stop.step, "why": stop.why})
            continue
        # Every check passed: only now does anything reach the destination.
        os.makedirs(dest, exist_ok=True)
        out = os.path.join(dest, item)
        stage = out + ".part"
        if os.path.isdir(stage):
            shutil.rmtree(stage)
        elif os.path.exists(stage):
            os.remove(stage)
        if os.path.isdir(found):
            copy_tree_plain(found, stage)
        else:
            copy_plain(found, stage)
        if os.path.isdir(out):
            shutil.rmtree(out)
        elif os.path.exists(out):
            os.remove(out)
        os.replace(stage, out)
        final = os.path.join(out, os.path.relpath(target, found)) if os.path.isdir(out) else out
        with open(final, "rb") as fh:
            digest = hashlib.sha256(fh.read()).hexdigest()
        return {"ok": True, "path": out, "sha256": digest, "major": major, "version": product.get("version", "")}
    last = tried[-1] if tried else {"step": "catalog", "why": "no macOS major was given"}
    return {"ok": False, "step": last["step"], "why": last["why"], "fallback": ITEMS[item]["fallback"], "tried": tried}


def say(result, item):
    """One line a window can show."""
    if result["ok"]:
        src = f"macOS {result['major']} installer" if isinstance(result["major"], int) else result["major"]
        return f"OK {item} from Apple's {src}, sha256 {result['sha256'][:16]}"
    fb = f"; using {result['fallback']}" if result.get("fallback") else "; no stand-in exists"
    return f"STOP {item}: step {result['step']} failed ({result['why']}){fb}"


def live_expand(pkg, tree):
    """Expands the downloaded installer package with Apple's pkgutil (the --live path's expand step)."""
    os.makedirs(tree, exist_ok=True)
    r = subprocess.run(["/usr/sbin/pkgutil", "--expand-full", pkg, os.path.join(tree, "pkg")], capture_output=True, text=True)
    if r.returncode:
        raise OSError(r.stderr.strip()[:200] or "pkgutil could not expand the installer")


def main(argv):
    if len(argv) == 3 and argv[0] == "--list":
        if not (os.path.isfile(argv[1]) or os.path.isdir(argv[1])):
            print(f"STOP {argv[1]} is not a file or an installer app", file=sys.stderr)
            return 2
        try:
            res = list_installer(argv[1], argv[2])
        except FetchStop as stop:
            print(f"STOP list: {stop.why}", file=sys.stderr)
            return 1
        print(render_listing(res))
        return 0 if res["control"] else 1
    pinned = None
    if len(argv) == 7 and argv[0] == "--installer" and argv[5] == "--pkg-sha256":
        pinned, argv = argv[6], argv[:5]
    if len(argv) == 5 and argv[0] == "--installer":
        pkg, item, work, dest = argv[1:]
        if not (os.path.isfile(pkg) or os.path.isdir(pkg)):
            print(f"STOP {item}: {pkg} is not a file or an installer app", file=sys.stderr)
            return 2
        result = fetch_item(item, work, dest, installer=pkg, pinned_sha256=pinned)
        print(say(result, item))
        for t in result.get("tried", []):
            print(f"  {t['major']}: {t['step']}: {t['why']}")
        return 0 if result["ok"] else 1
    if len(argv) < 4 or argv[0] != "--live":
        print(__doc__.split("\n\n")[-1].strip())
        print("refusing: the real download (about 18 GB) needs --live", file=sys.stderr)
        return 2
    item, work, dest = argv[1:4]
    majors = tuple(int(m) for m in argv[4:]) or None

    result = fetch_item(item, work, dest, majors, expand=live_expand)
    print(say(result, item))
    for t in result.get("tried", []):
        print(f"  macOS {t['major']}: {t['step']}: {t['why']}")
    return 0 if result["ok"] else 1


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
