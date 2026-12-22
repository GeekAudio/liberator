"""The MediaTek Wi-Fi firmware (mt7921, mt7922, mt7925) is a T2 fetch from the linux-firmware tag, pinned per file, never mirrored."""
import json
import pathlib
import re
import unittest

from p1401 import components, licenses

ROOT = pathlib.Path(__file__).resolve().parents[1]
TAG = "20261124"
# the names the Linux mt76 driver loads (drivers/net/wireless/mediatek/mt76/mt7921/mt7921.h and mt7925/mt7925.h, v6.14)
LOADED = {
    "mt7921": ["mediatek/WIFI_RAM_CODE_MT7961_1.bin", "mediatek/WIFI_MT7961_patch_mcu_1_2_hdr.bin"],
    "mt7922": ["mediatek/WIFI_RAM_CODE_MT7922_1.bin", "mediatek/WIFI_MT7922_patch_mcu_1_1_hdr.bin"],
    "mt7925": ["mediatek/mt7925/WIFI_RAM_CODE_MT7925_1_1.bin", "mediatek/mt7925/WIFI_MT7925_PATCH_MCU_1_1_hdr.bin"],
}


def rows():
    return [r for r in components.load() if r["repo"] == "firmware/linux-firmware"]


class Mt76Firmware(unittest.TestCase):
    def test_every_file_the_driver_loads_has_one_pinned_row(self):
        got = sorted(r["asset"] for r in rows())
        want = sorted(f for fs in LOADED.values() for f in fs)
        self.assertEqual(got, want)

    def test_each_row_is_pinned_by_tag_hash_and_size_from_the_authors_tag(self):
        for r in rows():
            self.assertEqual((r["tier"], r["tag"], r["spdx"]), ("T2", TAG, "LicenseRef-LICENCE.mediatek"), r["id"])
            self.assertEqual(r["url"], "https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/plain/%s?h=%s" % (r["asset"], TAG))
            self.assertRegex(r["sha256"], r"^[0-9a-f]{64}$")
            self.assertGreater(r["size"], 50000)
            self.assertTrue(r["pending"], "not used until the macOS 27 MediaTek driver exists")

    def test_the_licence_row_says_never_hosted(self):
        key, entry = licenses.project("firmware/linux-firmware")
        self.assertEqual(entry["license"], "LicenseRef-LICENCE.mediatek")
        self.assertTrue(entry.get("fetch_only"))
        self.assertFalse(licenses.hostable(rows()[0]["url"])[0])

    def test_mirror_json_does_not_name_it(self):
        text = (ROOT / "p1401/mirror.json").read_text()
        self.assertNotIn("linux-firmware", text)
        self.assertNotIn("WIFI_RAM_CODE", text)
        for r in rows():
            self.assertNotIn(r["sha256"], text)

    def test_notice_names_it(self):
        self.assertIn("MediaTek MT7925 RAM code", (ROOT / "NOTICE.md").read_text())


class Mt76IdTable(unittest.TestCase):
    """The ids come from mt7925/pci.c and mt7921/pci.c (v6.14); the port is not built, so they only change a notice."""

    def test_ids_are_exactly_the_two_pci_tables(self):
        from p1401 import netsupport as n
        self.assertEqual(sorted(n.MT76_PORT_IDS), sorted([
            "14C3-7925", "14C3-0717", "14C3-7961", "14C3-7922", "0B48-7922", "14C3-0608", "14C3-0616", "14C3-7920"]))
        self.assertFalse(n.MT76_PORT_BUILT)

    def test_every_listed_wifi_id_is_in_the_port_table(self):
        from p1401 import netsupport as n
        self.assertFalse(set(n.MEDIATEK_WIFI_IDS) - set(n.MT76_PORT_IDS))

    def test_a_7925_machine_is_told_in_development_and_gets_no_kext(self):
        from p1401 import netsupport as n
        notices = []

        class K:
            def check_kext(self, *a):
                raise AssertionError("no kext may be added for an unbuilt port")

        class O:
            k = K()
        n.apply_kexts(O(), {"Network": {"w": {"Device ID": "14C3-7925"}}}, "27.0", notices)
        self.assertTrue(any("in development" in x and "MT7925" in x for x in notices), notices)

    def test_when_built_the_notice_goes_away(self):
        from p1401 import netsupport as n
        old = n.MT76_PORT_BUILT
        n.MT76_PORT_BUILT = True
        try:
            notices = []
            n.apply_kexts(type("O", (), {"k": None})(), {"Network": {"w": {"Device ID": "14C3-7925"}}}, "27.0", notices)
            self.assertFalse(any("in development" in x for x in notices), notices)
        finally:
            n.MT76_PORT_BUILT = old


if __name__ == "__main__":
    unittest.main()
