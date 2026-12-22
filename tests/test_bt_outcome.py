"""WIF-W3: every Bluetooth id in the census' no-driver list has exactly one outcome (a loader or a named dongle route)."""
import os
import re
import unittest

from p1401 import bt_outcome, netsupport, unsupported

CENSUS = os.path.join(os.path.dirname(__file__), "..", "docs", "machine-census.md")


def census_bluetooth_ids():
    """The device ids of the 'Bluetooth' rows in the census's no-driver table (the rows whose name says Bluetooth)."""
    ids = []
    for line in open(CENSUS, encoding="utf-8"):
        m = re.match(r"\|\s*([^|]*Bluetooth[^|]*)\|\s*\d+\s*\|\s*([0-9A-F]{4}-[0-9A-F]{4})\s*\|\s*no driver", line)
        if m:
            ids.append(m.group(2))
    return ids


class Outcomes(unittest.TestCase):
    def test_the_census_has_the_rows_we_expect_so_the_loop_below_is_not_empty(self):
        ids = census_bluetooth_ids()
        self.assertGreaterEqual(len(ids), 20, ids)      # positive control: the parser finds the known rows
        self.assertIn("0489-E111", ids)

    def test_every_census_id_is_either_mapped_in_this_table_or_matched_by_a_loader_or_an_engine_list(self):
        import sys
        sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "upstream", "OpCore-Simplify"))
        from Scripts.datasets import pci_data
        engine = set(pci_data.AtherosBluetoothIDs + pci_data.BroadcomBluetoothIDs + pci_data.IntelBluetoothIDs + pci_data.RealtekBluetoothIDs)
        missing = []
        for i in census_bluetooth_ids():
            # 8087-0037 and the translated-name Intel row belong to the Intel Bluetooth chain (WIF-W4), not this table
            if i.startswith("8087-") or bt_outcome.outcome(i) or i in engine or i in netsupport.MEDIATEK_BT_IDS:
                continue
            missing.append(i)
        self.assertEqual(missing, [])

    def test_mediatek_ids_in_this_table_are_exactly_the_ones_the_netsupport_loader_list_carries(self):
        for i, (kind, _) in bt_outcome.OUTCOMES.items():
            if kind == bt_outcome.MEDIATEK:
                self.assertIn(i, netsupport.MEDIATEK_BT_IDS, i)

    def test_a_dongle_id_is_never_given_a_loader_and_realtek_is_only_named_not_added_on_15_26(self):
        for i, (kind, chip) in bt_outcome.OUTCOMES.items():
            if kind == bt_outcome.DONGLE:
                self.assertNotIn(i, netsupport.MEDIATEK_BT_IDS, i)
                self.assertTrue(chip)
        self.assertEqual(bt_outcome.outcome("0BDA-C821")[0], bt_outcome.REALTEK)

    def test_the_build_notice_carries_the_outcome_and_unknown_ids_get_the_plain_text(self):
        t = unsupported._text("Bluetooth", "Realtek Bluetooth Adapter", {"Device ID": "0BDA-5852"}, False)
        self.assertIn("Realtek chip", t)
        self.assertIn("Broadcom", t)
        t2 = unsupported._text("Bluetooth", "Mystery", {"Device ID": "1234-5678"}, False)
        self.assertIn("no macOS driver", t2)
        self.assertNotIn("Realtek chip", t2)


if __name__ == "__main__":
    unittest.main()
