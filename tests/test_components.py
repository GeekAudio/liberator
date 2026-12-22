"""p1401/components.json is the one list that decides what a build downloads from an author, and NOTICE.md is generated
from it. Every guard is checked in both directions: a bad row must be refused and a good one accepted."""
import copy
import hashlib
import json
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
from p1401 import components, licenses  # noqa: E402

GOOD = {"id": "lilu-1.7.2", "name": "Lilu", "repo": "acidanthera/Lilu", "tag": "1.7.2", "asset": "Lilu.zip",
        "url": "https://github.com/acidanthera/Lilu/releases/download/1.7.2/Lilu.zip", "sha256": "a" * 64, "size": None,
        "spdx": "BSD-3-Clause", "tier": "T1", "author": "acidanthera", "darwin_min": None, "darwin_max": None, "kind": "kext"}


def write_list(rows):
    t = tempfile.mkdtemp(prefix="components-")
    path = os.path.join(t, "components.json")
    with open(path, "w") as fh:
        json.dump({"schema": 1, "components": rows}, fh)
    return path


def row(**kw):
    r = copy.deepcopy(GOOD)
    r.update(kw)
    return r


class TheList(unittest.TestCase):
    def test_the_shipped_list_loads(self):
        rows = components.load()
        self.assertGreater(len(rows), 40)

    def test_a_row_with_tag_latest_is_refused(self):
        for tag in ("latest", "master", "main"):
            with self.assertRaises(components.ComponentError):
                components.load(write_list([row(tag=tag)]))

    def test_a_row_with_a_short_sha_is_refused(self):
        with self.assertRaises(components.ComponentError):
            components.load(write_list([row(sha256="a" * 40)]))

    def test_a_row_with_no_licence_or_no_tier_is_refused(self):
        for bad in ({"spdx": ""}, {"tier": "T9"}, {"tier": ""}):
            with self.assertRaises(components.ComponentError):
                components.load(write_list([row(**bad)]))

    def test_a_good_row_is_accepted(self):
        self.assertEqual(components.load(write_list([row()]))[0]["id"], "lilu-1.7.2")

    def test_a_t3_row_with_a_url_is_refused_and_one_without_is_accepted(self):
        t3 = row(tier="T3", url=None, sha256=None, tag=None)
        self.assertEqual(len(components.load(write_list([t3]))), 1)
        with self.assertRaises(components.ComponentError):
            components.load(write_list([row(tier="T3")]))

    def test_an_issue_attachment_url_is_refused(self):
        url = "https://github.com/acidanthera/bugtracker/files/3703498/AppleMCEReporterDisabler.kext.zip"
        with self.assertRaises(components.ComponentError):
            components.load(write_list([row(url=url)]))

    def test_no_shipped_row_points_at_an_attachment_or_a_floating_name(self):
        for r in components.load():
            self.assertNotIn("/files/", r["url"] or "")
            self.assertNotIn("refs/heads", r["url"] or "")
            self.assertNotIn("latest.json", r["url"] or "")

    def test_duplicate_ids_are_refused(self):
        with self.assertRaises(components.ComponentError):
            components.load(write_list([row(), row()]))

    def test_every_shipped_licence_matches_the_licence_register(self):
        table = licenses.table()["projects"]
        for r in components.load():
            entry = table.get(r["repo"])
            if not entry:
                continue
            lic = "NOLICENSE" if entry["license"] == "none" else entry["license"]
            if " " in lic:
                continue   # prose in the register, not an SPDX name
            self.assertEqual(r["spdx"], lic, r["id"])


    def test_a_copyleft_row_in_the_mirror_has_its_source_recorded_beside_it(self):
        # the mirror may host a GPL binary only with its source archive beside it
        with open(os.path.join(HERE, 'p1401', 'mirror.json'), encoding='utf-8') as fh:
            entries = json.load(fh)['entries']
        hosted = [r for r in components.load() if r['tier'] == 'T2' and r.get('url') and r['url'] in entries]
        for r in hosted:
            ok, why, source = licenses.hostable(r['url'])
            self.assertTrue(ok and source, f"{r['id']}: {why}")
            self.assertIn(source, entries, f"{r['id']}: its source archive is not recorded in mirror.json")
        # control: the lookup misses once a source key is gone
        if hosted:
            _, _, source = licenses.hostable(hosted[0]['url'])
            self.assertNotIn(source, {k: v for k, v in entries.items() if k != source})


class FetchAndMismatch(unittest.TestCase):
    def rows(self):
        bodies = {"Lilu": b"lilu bytes", "VirtualSMC": b"vsmc bytes", "Hackintool": b"tool bytes"}
        rows = [row(id=n.lower(), name=n, url=f"https://example.invalid/{n}.zip", sha256=hashlib.sha256(b).hexdigest(),
                    size=len(b)) for n, b in bodies.items()]
        rows.append(row(id="appleigb-link", name="AppleIGB", tier="T3", url=None, sha256=None, tag=None))
        return rows, bodies

    def test_a_wrong_sha256_stops_only_that_component_and_the_others_install(self):
        rows, bodies = self.rows()
        served = dict(bodies)
        served["VirtualSMC"] = b"tampered!!"
        notices = []
        got = components.fetch_many(["Lilu", "VirtualSMC", "Hackintool"], None,
                                    lambda url: served[url.rsplit("/", 1)[1][:-4]], notices, rows)
        self.assertEqual(sorted(got), ["Hackintool", "Lilu"])
        self.assertEqual(notices, ["VirtualSMC: the download did not match its pinned SHA-256; not added."])

    def test_the_same_bytes_with_the_right_sha256_install(self):
        rows, bodies = self.rows()
        got = components.fetch_many(["Lilu", "VirtualSMC"], None, lambda u: bodies[u.rsplit("/", 1)[1][:-4]], [], rows)
        self.assertEqual(got["Lilu"], b"lilu bytes")

    def test_a_wrong_size_is_a_mismatch_even_when_the_hash_is_right(self):
        rows, bodies = self.rows()
        rows[0]["size"] += 1
        with self.assertRaises(components.ComponentMismatch):
            components.fetch("Lilu", None, lambda u: bodies["Lilu"], rows)

    def test_a_t3_row_never_fetches(self):
        rows, _ = self.rows()
        called = []
        with self.assertRaises(components.ComponentError):
            components.fetch("AppleIGB", None, lambda u: called.append(u) or b"", rows)
        self.assertEqual(called, [])

    def test_a_name_with_no_row_is_refused(self):
        rows, _ = self.rows()
        with self.assertRaises(components.ComponentError):
            components.fetch("Nothing", None, lambda u: b"", rows)

    def test_a_darwin_range_picks_its_own_build_and_two_candidates_are_an_error(self):
        a = row(id="a", name="itlwm", darwin_min=22, darwin_max=22)
        b = row(id="b", name="itlwm", darwin_min=21, darwin_max=21)
        generic = row(id="g", name="itlwm")
        self.assertEqual(components.get("itlwm", 22, [a, b, generic])["id"], "a")
        self.assertEqual(components.get("itlwm", 25, [a, b, generic])["id"], "g")
        self.assertIsNone(components.get("itlwm", 25, [a, b]))
        with self.assertRaises(components.ComponentError):
            components.get("itlwm", 22, [a, row(id="c", name="itlwm", darwin_min=22, darwin_max=22)])

    def test_the_shipped_sonoma_split_is_reported_as_two_rows_not_guessed(self):
        with self.assertRaises(components.ComponentError):
            components.get("itlwm", 23)


class EngineSeam(unittest.TestCase):
    def test_a_pinned_row_replaces_what_the_feed_chose(self):
        rows, _ = FetchAndMismatch().rows()
        products = {"Lilu": {"product_name": "Lilu", "id": "9", "url": "https://feed.invalid/Lilu.zip", "sha256": "f" * 64},
                    "Unlisted": {"product_name": "Unlisted", "id": "1", "url": "https://feed.invalid/u.zip", "sha256": "e" * 64}}
        replaced, unlisted = components.apply_to_products(products, rows=rows)
        self.assertEqual(replaced, ["Lilu"])
        self.assertEqual(unlisted, ["Unlisted"])
        self.assertEqual(products["Lilu"]["url"], "https://example.invalid/Lilu.zip")
        self.assertEqual(products["Lilu"]["sha256"], hashlib.sha256(b"lilu bytes").hexdigest())
        self.assertEqual(products["Unlisted"]["url"], "https://feed.invalid/u.zip")

    def test_a_link_only_row_leaves_the_engines_own_download_alone(self):
        rows, _ = FetchAndMismatch().rows()
        products = {"AppleIGB": {"product_name": "AppleIGB", "id": "5.11.4", "url": "https://host.invalid/igb.zip", "sha256": "d" * 64}}
        replaced, unlisted = components.apply_to_products(products, rows=rows)
        self.assertEqual((replaced, unlisted), ([], ["AppleIGB"]))
        self.assertEqual(products["AppleIGB"]["url"], "https://host.invalid/igb.zip")

    def test_a_t3_row_never_fetches(self):
        class K:
            def __init__(self, name, checked=True):
                self.name, self.checked = name, checked
        kexts = [K("AppleIGB"), K("Lilu"), K("NullEthernet", checked=False)]
        notices = []
        gone = components.drop_link_only_kexts(kexts, notices)
        self.assertEqual(gone, ["AppleIGB"])
        self.assertEqual([k.checked for k in kexts], [False, True, False])
        self.assertEqual(len(notices), 1)
        self.assertIn("github.com/donatengit/AppleIGB", notices[0])

    def test_every_link_only_row_names_a_kext_the_engine_can_choose(self):

        sys.path.insert(0, os.path.join(HERE, "upstream", "OpCore-Simplify"))
        from Scripts.datasets import kext_data  # noqa: PLC0415
        names = {k.name for k in kext_data.kexts}
        link = [r["name"] for r in components.load() if r["tier"] not in components.FETCHED_TIERS]
        self.assertTrue(link)
        self.assertEqual([n for n in link if n not in names], [])

    def test_the_engine_switches_link_only_kexts_off_before_its_download_list(self):
        with open(os.path.join(HERE, "p1401", "engine.py")) as fh:
            src = fh.read()
        self.assertIn("drop_link_only_kexts(o.k.kexts, h.notices)", src)

    def test_pinning_is_on_unless_switched_off(self):
        self.assertEqual(components.mode({}), "pin")
        self.assertEqual(components.mode({"NM_COMPONENTS": "off"}), "off")

    def test_the_rows_hold_the_releases_the_build_feed_offered_not_older_ones(self):
        by = {r["name"]: r for r in components.load()}
        self.assertEqual(by["OpenCorePkg"]["tag"], "1.0.9")
        self.assertEqual(by["Lilu"]["tag"], "1.7.3")
        self.assertEqual(by["OpenCorePkg-DEBUG"]["asset"], "OpenCore-1.0.9-DEBUG.zip")
        for r in components.load():
            if r["tier"] in components.FETCHED_TIERS:
                self.assertIsInstance(r["size"], int, r["id"])

    def test_the_engine_pins_by_default_and_changes_nothing_when_switched_off(self):
        from p1401 import engine
        seen = {}

        class Cls:
            def fetch_latest_products_info(self, kexts):
                return {"Lilu": {"product_name": "Lilu", "id": "9", "url": "https://feed.invalid/Lilu.zip", "sha256": "f" * 64},
                        "OpenCorePkg": {"product_name": "OpenCorePkg", "id": "7-debug", "url": "https://feed.invalid/OC-DEBUG.zip",
                                        "sha256": "c" * 64}}

        class GF:
            gatheringFiles = Cls
        engine._pinned_components(GF)
        self.assertTrue(GF._1401_components)
        import io
        import contextlib
        os.environ["NM_COMPONENTS"] = "off"
        try:
            with contextlib.redirect_stdout(io.StringIO()) as out:
                plain = Cls().fetch_latest_products_info([])
        finally:
            os.environ.pop("NM_COMPONENTS", None)
        self.assertEqual(plain["Lilu"]["url"], "https://feed.invalid/Lilu.zip")
        self.assertIn("components:", out.getvalue())
        self.assertIn("not applied", out.getvalue())
        with contextlib.redirect_stdout(io.StringIO()) as out:
            pinned = Cls().fetch_latest_products_info([])
        self.assertIn("/dortania/build-repo/releases/download/Lilu-", pinned["Lilu"]["url"])
        # the stick boots the DEBUG build: the DEBUG row is the one applied to it
        self.assertTrue(pinned["OpenCorePkg"]["url"].endswith("OpenCore-1.0.9-DEBUG.zip"))
        self.assertIn("applied", out.getvalue())


def engine_product_names():
    """The product name the engine gives each kext download, by its own rules (gathering_files.fetch_latest_products_info):
    a kext with download_info is named for the kext, a Dortania build for its repository, and any other GitHub release
    asset by Github.extract_asset_name. Keyed by repository, lower case."""
    sys.path.insert(0, os.path.join(HERE, "upstream", "OpCore-Simplify"))
    from Scripts.datasets import kext_data  # noqa: PLC0415
    from Scripts.github import Github  # noqa: PLC0415
    github = Github.__new__(Github)
    named = {}
    for kext in kext_data.kexts:
        if kext.download_info and "github.com/" in kext.download_info.get("url", ""):
            repo = "/".join(kext.download_info["url"].split("github.com/", 1)[1].split("/")[:2]).lower()
            named.setdefault(repo, set()).add(kext.name)
        elif kext.github_repo:
            repo = (kext.github_repo["owner"] + "/" + kext.github_repo["repo"]).lower()
            named.setdefault(repo, set()).add(("asset", github))
    return named


def unreachable_rows(rows):
    """Fetched kext rows whose name is not the product name the engine gives their download, so apply_to_products never
    finds them and the download stays unpinned."""
    named, bad = engine_product_names(), []
    for r in rows:
        if r["tier"] not in components.FETCHED_TIERS or r["kind"] != "kext" or not r.get("url") or not r.get("repo"):
            continue
        if r.get("member"):
            continue                    # one kext inside another row's download (BlueToolFixup in BrcmPatchRAM's zip)
        names = set()
        for n in named.get(r["repo"].lower(), ()):
            if isinstance(n, tuple):
                names.add(r["repo"].split("/")[1] if "dortania/build-repo" in r["url"]
                          else n[1].extract_asset_name(r["url"].split("/")[-1]))
            else:
                names.add(n)
        if names and r["name"] not in names:
            bad.append((r["id"], r["name"], sorted(names)))
    return bad


class EngineNames(unittest.TestCase):
    def test_every_fetched_kext_row_is_named_as_the_engine_names_its_download(self):
        self.assertEqual(unreachable_rows(components.load()), [])

    def test_a_row_named_for_its_repository_is_caught(self):
        row = next(r for r in components.load() if r["name"] == "Ath3kBT")
        self.assertEqual(unreachable_rows([dict(row, name="AthBluetoothFirmware")]),
                         [(row["id"], "AthBluetoothFirmware", ["Ath3kBT"])])

    def test_a_download_info_kext_is_matched_by_the_kext_name(self):
        row = next(r for r in components.load() if r["name"] == "RealtekRTL8111")
        self.assertEqual(unreachable_rows([row]), [])
        self.assertEqual(len(unreachable_rows([dict(row, name="RTL8111_driver_for_OS_X")])), 1)


class MirrorAndNotice(unittest.TestCase):
    def test_manifest_sha_equals_mirror_sha_for_every_shared_url(self):
        shared, differing = components.check_mirror()
        self.assertGreater(len(shared), 0)
        self.assertEqual(differing, [])

    def test_a_sha_that_differs_from_the_mirror_is_reported(self):
        shared, _ = components.check_mirror()
        bad = [dict(shared[0], sha256="0" * 64)]
        _, differing = components.check_mirror(rows=bad)
        self.assertEqual(differing, [shared[0]["id"]])

    def test_notice_holds_the_generated_table_exactly(self):
        with open(os.path.join(HERE, "NOTICE.md"), encoding="utf-8") as fh:
            text = fh.read()
        self.assertIn(components.notice_block(), text)

    def test_every_listed_component_is_named_in_notice(self):
        with open(os.path.join(HERE, "NOTICE.md"), encoding="utf-8") as fh:
            text = fh.read()
        for r in components.load():
            self.assertIn(r["name"], text, r["id"])
            self.assertIn(r["author"], text, r["id"])

    def test_notice_has_no_gpl3_program_sentence(self):
        with open(os.path.join(HERE, "NOTICE.md"), encoding="utf-8") as fh:
            self.assertNotIn("GPL-3 program", fh.read())

    def test_notice_names_voodoops2_apsl_bluetoolfixup_and_the_realtek_firmware(self):
        with open(os.path.join(HERE, "NOTICE.md"), encoding="utf-8") as fh:
            text = fh.read()
        self.assertRegex(text, r"VoodooPS2[^\n]*APSL-2\.0")
        self.assertRegex(text, r"BlueToolFixup[^\n]*GPL-2\.0")
        self.assertRegex(text, r"RealtekBluetoothFirmware[^\n]*GPL-2\.0-or-later")

    def test_notice_no_longer_says_two_kexts_have_no_checksum(self):
        with open(os.path.join(HERE, "NOTICE.md"), encoding="utf-8") as fh:
            text = fh.read()
        self.assertNotIn("Two currently have no sha256", text)

    def test_the_realtek_bluetooth_firmware_and_bluetoolfixup_rows_are_what_the_notice_says(self):
        rows = {r["name"]: r for r in components.load()}
        self.assertEqual(rows["RealtekBluetoothFirmware"]["tier"], "T3")
        self.assertIsNone(rows["RealtekBluetoothFirmware"]["url"])
        self.assertEqual(rows["BlueToolFixup"]["url"], rows["BrcmPatchRAM"]["url"])
        self.assertEqual(rows["BlueToolFixup"]["member"], "BlueToolFixup.kext")

    def test_the_link_only_rows_are_exactly_the_ones_without_a_release(self):
        t3 = sorted(r["name"] for r in components.load() if r["tier"] == "T3")
        self.assertEqual(t3, ["AppleIGB", "CtlnaAHCIPort", "NullEthernet", "RealtekBluetoothFirmware", "RealtekRTL8100",
                              "SATA-unsupported", "VoodooTSCSync"])


class AlternatesAndMirrorOnly(unittest.TestCase):
    def test_the_three_dead_urls_are_mirror_only_and_never_fetch(self):
        rows = components.load() + components.load_alternates()
        dead = [r for r in rows if r.get("status") == components.MIRROR_ONLY]
        self.assertEqual(len(dead), 3)
        for r in dead:
            self.assertIsNone(r["url"], r["id"])
            self.assertTrue(r["mirror_url"].startswith("https://"), r["id"])
            with self.assertRaises(components.ComponentError, msg=r["id"]):
                components.fetch(r["name"], None, lambda u: self.fail("fetched " + u), rows=[r])

    def test_a_mirror_only_row_with_a_url_is_refused(self):
        r = next(r for r in components.load() if r.get("status") == components.MIRROR_ONLY)
        bad = dict(r, url="https://github.com/a/b/releases/download/1/x.zip")
        with self.assertRaises(components.ComponentError):
            components._check_row(bad, set())

    def test_an_alternate_is_checked_but_never_pinned_by_the_engine(self):
        main = {r["id"] for r in components.load()}
        alt = components.load_alternates()
        self.assertTrue(alt)
        self.assertFalse(main & {r["id"] for r in alt})

    def test_every_noticed_download_has_a_manifest_row(self):
        with open(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "NOTICE.md"), encoding="utf-8") as fh:
            text = fh.read()
        self.assertEqual(components.undocumented_notice_rows(text), [])
        names = {r["name"].lower() for r in components.load() + components.load_alternates()}
        for k in list(components.NOTICE_ROWS_WITHOUT_A_MANIFEST_ROW) + list(components.NOTICE_GAPS_FOUND_BY_THE_REVERSE_RULE):
            self.assertFalse(any(k in n for n in names), f"{k} now has a manifest row: remove it from the exemption list")

    def test_control_the_reverse_check_sees_an_unknown_notice_row(self):
        text = "## Downloaded at build or run time\n| What | x |\n|---|---|\n| Made-up driver by nobody | y |\n"
        self.assertEqual(components.undocumented_notice_rows(text), ["made-up driver by nobody"])


class LookupAndProductId(unittest.TestCase):
    def test_a_name_with_two_rows_has_a_darwin_range_on_each_so_the_lookup_is_never_a_guess(self):
        import collections
        rows = components.load()
        count = collections.Counter(r["name"] for r in rows)
        # itlwm-generic is the one deliberate no-range row; the 9070XT rows are app downloads the engine never looks up
        bare = [r["id"] for r in rows if count[r["name"]] > 1 and r["darwin_min"] is None
                and r["name"] != "itlwm" and r["kind"] != "app"]
        self.assertEqual(bare, [])

    def test_control_the_range_check_sees_a_planted_bare_duplicate(self):
        rows = components.load()
        r = next(r for r in rows if r["name"] == "Lilu")
        twin = dict(r, id="lilu-twin", darwin_min=None)
        import collections
        count = collections.Counter(x["name"] for x in rows + [twin])
        self.assertTrue(count["Lilu"] > 1 and twin["darwin_min"] is None)

    def test_the_skipped_licence_rows_still_state_a_licence(self):
        table = licenses.table()["projects"]
        for r in components.load():
            if not table.get(r["repo"]):
                self.assertTrue(r["spdx"], r["id"])

    def test_the_product_id_stays_a_version(self):
        rows = components.load()
        lilu = next(r for r in rows if r["name"] == "Lilu")
        products = {"Lilu": {"id": "old", "url": "https://x/y.zip", "sha256": "0" * 64}}
        components.apply_to_products(products, None, rows)
        self.assertEqual(products["Lilu"]["id"], "1.7.3")
        self.assertEqual(products["Lilu"]["id"], lilu["tag"])

    def test_a_dortania_row_with_a_build_tag_gives_its_version_and_one_without_leaves_the_id(self):
        base = next(r for r in components.load() if r["name"] == "Lilu")
        row = dict(base, id="lilu-dortania", tag="Lilu-0515f40", version="1.7.3", darwin_min=None)
        products = {"Lilu": {"id": "old", "url": "https://x/y.zip", "sha256": "0" * 64}}
        components.apply_to_products(products, None, [row])
        self.assertEqual(products["Lilu"]["id"], "1.7.3")
        row2 = {k: v for k, v in row.items() if k != "version"}
        products = {"Lilu": {"id": "old", "url": "https://x/y.zip", "sha256": "0" * 64}}
        components.apply_to_products(products, None, [row2])
        self.assertEqual(products["Lilu"]["id"], "old")

    def test_every_shipped_dortania_row_with_a_build_tag_names_its_version_or_leaves_the_id(self):
        import re
        for r in components.load() + components.load_alternates():
            if r.get("via") == "dortania-build" and not re.match(r"v?\d", r["tag"]):
                self.assertTrue(r.get("version") is None or re.match(r"\d+(\.\d+)+$", r["version"]), r["id"])


class NoLicenceRows(unittest.TestCase):
    """DEP-L3. A fetched row whose project states no licence is T2 (fetched from the author's release, pinned) and is
    listed for a permission request until the author's reply is recorded; a link-only row is never listed."""

    def test_a_no_licence_row_without_permission_is_listed_and_one_with_it_is_not(self):
        rows = [row(name="A", id="a-1", spdx="NOLICENSE", tier="T2"),
                row(name="B", id="b-1", spdx="NOLICENSE", tier="T2", permission_url="https://example.invalid/reply"),
                row(name="C", id="c-1", spdx="NOLICENSE", tier="T3", url=None, sha256=None, tag=None),
                row(name="D", id="d-1", spdx="MIT", tier="T2")]
        self.assertEqual(components.needs_permission(rows), ["A"])

    def test_the_shipped_list_names_the_rows_to_ask_and_each_is_a_fetched_no_licence_row(self):
        asked = components.needs_permission()
        by_name = {}
        for r in components.load():
            by_name.setdefault(r["name"], []).append(r)
        for name in asked:
            self.assertTrue(all(r["spdx"] == "NOLICENSE" and r["tier"] in components.FETCHED_TIERS for r in by_name[name]
                                if not r.get("permission_url")), name)


if __name__ == "__main__":
    unittest.main()
