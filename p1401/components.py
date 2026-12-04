"""The pinned list of third-party components (components.json) and the code that reads it.

Every component 1401 downloads from its author is one row: the release tag, the asset, its URL, its SHA-256, its
licence and its tier. A download is accepted only when it matches its row, and a mismatch stops that one component:
the others in the same build go on.

Tiers: T1 and T2 rows are fetched by 1401 from the author's release. T3 and T4 rows have no URL and no SHA-256: they are
recorded so the list is complete, 1401 never fetches them from here, and fetch() refuses them. The engine keeps its
existing way of getting a T3 component; this file does not change it.

The engine reads the list through apply_to_products() on every build. Each row records the exact release the build used when
the list was made (for the components the build feed covers, the feed's own build and SHA-256), so pinning never moves a
build backwards; a newer release is a deliberate edit of its row. NM_COMPONENTS=off switches pinning off for one beta.

components.json is checked against mirror.json by check_mirror(); the mirror's policy is not touched by this module."""
import hashlib
import json
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
PATH = os.path.join(HERE, "components.json")
MIRROR = os.path.join(HERE, "mirror.json")
TIERS = ("T1", "T2", "T3", "T4")
FETCHED_TIERS = ("T1", "T2")
FLOATING_TAGS = ("latest", "master", "main", "head", "stable")
_SHA = re.compile(r"[0-9a-f]{64}\Z")
ENV = "NM_COMPONENTS"
MIRROR_ONLY = "url-404-mirror-only"   # the pinned URL no longer answers; the row records the file the mirror holds


class ComponentError(ValueError):
    """The list is malformed, or a name has no usable row."""


class ComponentMismatch(ComponentError):
    """A download did not match the size or SHA-256 of its row. Only that component is dropped."""

    def __init__(self, name):
        super().__init__(f"{name}: the download did not match its pinned SHA-256; not added.")
        self.name = name


def _check_row(row, seen):
    where = f"component {row.get('id')!r}"
    for key in ("id", "name", "spdx", "tier", "kind"):
        if not isinstance(row.get(key), str) or not row[key].strip():
            raise ComponentError(f"{where} has no {key}")
    if row["id"] in seen:
        raise ComponentError(f"{where} appears twice")
    seen.add(row["id"])
    if row["tier"] not in TIERS:
        raise ComponentError(f"{where} has tier {row['tier']!r}, not one of {TIERS}")
    lo, hi = row.get("darwin_min"), row.get("darwin_max")
    for v in (lo, hi):
        if v is not None and not isinstance(v, int):
            raise ComponentError(f"{where} has a Darwin limit that is not a whole number")
    if lo is not None and hi is not None and lo > hi:
        raise ComponentError(f"{where} has darwin_min above darwin_max")
    if row.get("status") == MIRROR_ONLY:
        # a verified file whose author URL is gone: recorded with the SHA-256 and the URL it was recorded under, never fetched
        if not isinstance(row.get("sha256"), str) or not _SHA.match(row["sha256"]):
            raise ComponentError(f"{where} has no full lower-case SHA-256")
        if row.get("url") is not None or not str(row.get("mirror_url", "")).startswith("https://"):
            raise ComponentError(f"{where} is mirror-only: it has no url and names the mirror_url it was recorded under")
        size = row.get("size")
        if not isinstance(size, int) or size <= 0:
            raise ComponentError(f"{where} has a size that is not a positive whole number")
    elif row["tier"] in FETCHED_TIERS:
        tag = row.get("tag")
        if not isinstance(tag, str) or not tag.strip() or tag.lower() in FLOATING_TAGS:
            raise ComponentError(f"{where} has no fixed tag (got {tag!r})")
        if not isinstance(row.get("sha256"), str) or not _SHA.match(row["sha256"]):
            raise ComponentError(f"{where} has no full lower-case SHA-256")
        url = row.get("url")
        if not isinstance(url, str) or not url.startswith("https://"):
            raise ComponentError(f"{where} has no https URL")
        if "/files/" in url and "github.com/" in url and "/releases/" not in url:
            raise ComponentError(f"{where} points at an issue attachment, whose bytes can change")
        size = row.get("size")
        if size is not None and (not isinstance(size, int) or size <= 0):
            raise ComponentError(f"{where} has a size that is not a positive whole number")
    else:
        if row.get("url") is not None or row.get("sha256") is not None:
            raise ComponentError(f"{where} is {row['tier']} and must have no URL and no SHA-256")


def _read(path):
    """The checked document: the rows the engine pins and the alternates (see load_alternates)."""
    with open(path or PATH, encoding="utf-8") as fh:
        doc = json.load(fh)
    if not isinstance(doc, dict) or doc.get("schema") != 1 or not isinstance(doc.get("components"), list):
        raise ComponentError("components.json is not schema 1")
    seen = set()
    for row in doc["components"] + list(doc.get("alternates") or []):
        if not isinstance(row, dict):
            raise ComponentError("a component row is not an object")
        _check_row(row, seen)
    return doc


def load(path=None):
    """Reads and checks the list; returns the rows. Raises ComponentError on the first problem."""
    return _read(path)["components"]


def load_alternates(path=None):
    """Verified rows for a component that already has a row for the same macOS versions with a different build (another
    release tag of the same version, so another SHA-256). They are checked and noticed like any row but apply_to_products
    never uses them: a wrong build must not be picked by order, so switching to one is a deliberate edit of the main row."""
    return list(_read(path).get("alternates") or [])


def load_in_tree(path=None):
    """The files in this tree that NullMoth built from a pinned upstream commit: [{id, path, sha256, source_commit, ...}].
    Every row must name its upstream repo and commit, and its sha256 must be that of the file in the tree."""
    with open(path or PATH, encoding="utf-8") as fh:
        rows = json.load(fh).get("built_in_tree") or []
    for r in rows:
        for key in ("id", "path", "source_repo", "source_commit", "spdx", "kind"):
            if not isinstance(r.get(key), str) or not r[key].strip():
                raise ComponentError(f"in-tree component {r.get('id')!r} has no {key}")
        if not _SHA.match(str(r.get("sha256"))):
            raise ComponentError(f"in-tree component {r['id']!r} has no full lower-case SHA-256")
    return rows


def in_tree_mismatches(root=None):
    """Ids of in-tree components whose file is missing or does not hash to its row."""
    root = root or os.path.dirname(HERE)
    bad = []
    for r in load_in_tree():
        try:
            with open(os.path.join(root, r["path"]), "rb") as fh:
                ok = hashlib.sha256(fh.read()).hexdigest() == r["sha256"]
        except OSError:
            ok = False
        if not ok:
            bad.append(r["id"])
    return bad


def needs_permission(rows=None):
    """Fetched rows whose project states no licence and that have no recorded permission: the ones to ask (L3). The
    list is reported, not acted on: a row stays fetchable until the author answers no."""
    rows = load() if rows is None else rows
    return sorted(r["name"] for r in rows if r["tier"] in FETCHED_TIERS and r["spdx"] == "NOLICENSE" and not r.get("permission_url"))


def rows_for(name, darwin=None, rows=None):
    """The rows of one component for a Darwin major. A row with its own Darwin range wins over a row with none; with no
    Darwin given only the rows with no range count."""
    rows = load() if rows is None else rows
    named = [r for r in rows if r["name"] == name]
    if darwin is not None:
        ranged = [r for r in named if (r.get("darwin_min") is not None or r.get("darwin_max") is not None)
                  and (r.get("darwin_min") is None or r["darwin_min"] <= darwin)
                  and (r.get("darwin_max") is None or darwin <= r["darwin_max"])]
        if ranged:
            return ranged
    return [r for r in named if r.get("darwin_min") is None and r.get("darwin_max") is None]


def get(name, darwin=None, rows=None):
    """The one row for a component, or None when it has none. More than one candidate is an error: a wrong build must
    not be picked by order."""
    found = rows_for(name, darwin, rows)
    if len(found) > 1:
        raise ComponentError(f"{name} has {len(found)} rows for Darwin {darwin}: {[r['id'] for r in found]}")
    return found[0] if found else None


def verify(row, body):
    """Raises ComponentMismatch unless body has the row's size (when it has one) and SHA-256."""
    if row.get("size") is not None and len(body) != row["size"]:
        raise ComponentMismatch(row["name"])
    if hashlib.sha256(body).hexdigest() != row["sha256"]:
        raise ComponentMismatch(row["name"])
    return body


def fetch(name, darwin, fetch_bytes, rows=None):
    """fetch_bytes(url) -> bytes is the engine's downloader (GitHub first, the mirror behind it). Returns the verified
    bytes. A T3 or T4 row, or a name with no row, is refused."""
    row = get(name, darwin, rows)
    if row is None:
        raise ComponentError(f"{name} has no row in components.json")
    if row.get("status") == MIRROR_ONLY or not row.get("url"):
        raise ComponentError(f"{name}: the pinned URL is gone and the file is only on the mirror; 1401 does not fetch it from here")
    if row["tier"] not in FETCHED_TIERS:
        raise ComponentError(f"{name} is {row['tier']}: 1401 does not fetch it from components.json")
    return verify(row, fetch_bytes(row["url"]))


def fetch_many(names, darwin, fetch_bytes, notices, rows=None):
    """Fetches each name; a mismatch or a refusal drops only that component, with a notice. Returns {name: bytes}."""
    out = {}
    for name in names:
        try:
            out[name] = fetch(name, darwin, fetch_bytes, rows)
        except ComponentMismatch as error:
            notices.append(str(error))
        except ComponentError as error:
            notices.append(f"{name}: {error}; not added.")
    return out


def mode(environ=None):
    """"pin" (the default) applies the rows to the engine's download list; "off" leaves the engine's list as it is."""
    return (environ if environ is not None else os.environ).get(ENV, "").strip().lower() or "pin"


def apply_to_products(products, darwin=None, rows=None, notices=None):
    """Replaces id, url and sha256 of every fetched product that has a T1/T2 row with the row's values, so the feed no
    longer decides what is downloaded. Products with no row, and T3/T4 rows, keep what the engine chose. Returns
    (replaced names, unlisted names). The product id is the row's version when it has one (a Dortania build's tag is
    "Lilu-0515f40", not a version), else its tag."""
    rows = load() if rows is None else rows
    replaced, unlisted = [], []
    for name, product in list(products.items()):
        try:
            row = get(name, darwin, rows)
        except ComponentError as error:
            if notices is not None:
                notices.append(f"{name}: {error}; the engine's own choice stays.")
            unlisted.append(name)
            continue
        if row is None or row["tier"] not in FETCHED_TIERS or not row.get("url"):
            unlisted.append(name)
            continue
        version = row.get("version") or (row["tag"] if re.match(r"v?\d", row["tag"]) else None)
        if product.get("url") != row["url"] and version:
            product["id"] = version + ("-debug" if row["id"].endswith("-debug") else "")
        product.update({"url": row["url"], "sha256": row["sha256"]})
        replaced.append(name)
    return replaced, unlisted


def drop_link_only_kexts(kexts, notices, rows=None):
    """Switches off every chosen kext whose row is link only (T3) or never fetched (T4), so the engine does not download it
    from wherever its own list points, and tells the user where the author publishes it. Switched off before the engine
    builds its download list: a product missing from that list stops the build. Returns the names switched off."""
    rows = load() if rows is None else rows
    tier = {}
    for r in rows:
        if r["tier"] not in FETCHED_TIERS:
            tier.setdefault(r["name"], r)
        else:
            tier[r["name"]] = None      # a fetched row for the same name wins (e.g. a newer release that is pinned)
    gone = []
    for k in kexts:
        row = tier.get(getattr(k, "name", None))
        if row and getattr(k, "checked", False):
            k.checked = False
            gone.append(k.name)
            where = row.get("source_url") or ""
            notices.append(f"{k.name} is not downloaded by 1401 ({row.get('note') or 'no pinned release'})."
                           + (f" To use it, download it from {where} and add it yourself." if where else ""))
    return gone


def check_mirror(rows=None, mirror_path=None):
    """Compares every row whose URL the mirror also holds: the SHA-256 must be the same. Returns (shared, differing)."""
    rows = load() if rows is None else rows
    with open(mirror_path or MIRROR, encoding="utf-8") as fh:
        entries = json.load(fh)["entries"]
    where = lambda r: r.get("url") or r.get("mirror_url")   # noqa: E731 - a mirror-only row is looked up by the URL it was recorded under
    shared = [r for r in rows if where(r) in entries]
    return shared, [r["id"] for r in shared if entries[where(r)]["sha256"] != r["sha256"]]


NOTICE_BEGIN = "<!-- components:begin (generated by python3 -m p1401.components; do not edit by hand) -->"
NOTICE_END = "<!-- components:end -->"
_NO_LICENCE = {"NOLICENSE": "no licence stated: fetched from the author, never copied", "NOASSERTION": "not stated by the project"}


def notice_block(rows=None):
    """The table of every listed component for NOTICE.md, one line per name and tag, built only from the rows so the
    two cannot disagree."""
    if rows is None:
        doc = _read(None)
        rows = doc["components"] + list(doc.get("alternates") or [])
    lines = [NOTICE_BEGIN, "", "| Component | Release | Author | License | How 1401 gets it |", "|---|---|---|---|---|"]
    merged = {}
    for r in rows:
        merged.setdefault((r["name"], r.get("tag") or "-", r["author"], r["spdx"], r["tier"]), []).append(r)
    how = {"T1": "the author's release, pinned by SHA-256", "T2": "the author's release, pinned by SHA-256",
           "T3": "link only: not fetched from this list", "T4": "never fetched"}
    for (name, tag, author, spdx, tier), group in sorted(merged.items()):
        extra = f" ({len(group)} builds)" if len(group) > 1 else ""
        via = "Dortania's build of the author's tagged commit, pinned by SHA-256" if group[0].get("via") == "dortania-build" else how[tier]
        lines.append(f"| {name}{extra} | {tag} | {author} | {_NO_LICENCE.get(spdx, spdx)} | {via} |")
    lines += ["", NOTICE_END]
    return "\n".join(lines)


def write_notice(path):
    """Replaces the marked block in NOTICE.md with notice_block(). Returns True when the file changed."""
    with open(path, encoding="utf-8") as fh:
        text = fh.read()
    start, end = text.find(NOTICE_BEGIN), text.find(NOTICE_END)
    if start < 0 or end < start:
        raise ComponentError(f"{path} has no components block to fill")
    new = text[:start] + notice_block() + text[end + len(NOTICE_END):]
    if new == text:
        return False
    with open(path + ".tmp", "w", encoding="utf-8") as fh:
        fh.write(new)
    os.replace(path + ".tmp", path)
    return True

# NOTICE rows for downloads that have no manifest row yet, each with the reason. A new entry here needs a reason.
NOTICE_ROWS_WITHOUT_A_MANIFEST_ROW = {
    "yt6801": "named in a build notice only; no release pin recorded in mirror.json",
}

# Rows that the reverse rule found in NOTICE on 12-02 that have no manifest row and no verified pin to make one from.
# Kept apart from the two above so they stay visible; the test fails the moment one of them gains a row (remove it then).
NOTICE_GAPS_FOUND_BY_THE_REVERSE_RULE = {
    "airportrtw": "the engine pins V2.3.3 but mirror.json records only V2.1.0, so there is no verified size and sha256 for the shipped build",
    "legioni2carrowlake": "released as 1.2.0; mirror.json has no record of it",
    "intelmklfixup": "released as 1.0.0; mirror.json has no record of it",
}


def undocumented_notice_rows(notice_text, rows=None):
    """The rows of NOTICE's 'Downloaded at build or run time' table that name no manifest row and are not in
    NOTICE_ROWS_WITHOUT_A_MANIFEST_ROW. The reverse of the generated table: a download that is noticed must be pinned."""
    if rows is None:
        doc = _read(None)
        rows = doc["components"] + list(doc.get("alternates") or [])
    start = notice_text.index("## Downloaded at build or run time")
    section = notice_text[start:]
    following = re.search(r"\n## ", section[5:])
    section = section[:following.start() + 5] if following else section
    names = {r["name"].lower() for r in rows}
    cells = [ln.split("|")[1].strip().lower() for ln in section.split("\n")
             if ln.startswith("|") and not ln.startswith("|---") and not ln.startswith("| What")]
    return [c for c in cells if not any(n in c for n in names) and not any(k in c for k in NOTICE_ROWS_WITHOUT_A_MANIFEST_ROW)
            and not any(k in c for k in NOTICE_GAPS_FOUND_BY_THE_REVERSE_RULE)]



if __name__ == "__main__":
    print("NOTICE.md updated" if write_notice(os.path.join(os.path.dirname(HERE), "NOTICE.md")) else "NOTICE.md already matches")

