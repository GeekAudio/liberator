"""GPU-G4 arms: the device-id spoof for Lexa cards (the RX 6650 XT works without one), only where it is safe to write."""
import unittest

from p1401 import amd_gpu, policy

PATH = "PciRoot(0x0)/Pci(0x1,0x0)/Pci(0x0,0x0)"


def card(did, path=PATH, bus="PCI"):
    return {"Manufacturer": "AMD", "Device ID": "1002-" + did, "PCI Path": path, "Bus Type": bus, "Device Type": "Discrete GPU"}


D15 = (24, 0, 0)    # macOS 15
D26 = (25, 0, 0)    # macOS 26


class Spoof(unittest.TestCase):
    def test_table_holds_dortanias_lexa_id_and_only_same_die_or_lexa_entries(self):
        # the table grew on purpose (same-die siblings of chips Apple accelerates, every Lexa id), never a guess
        self.assertEqual(amd_gpu.AMD_SPOOFS[0x699F], 0x67FF)
        self.assertEqual(amd_gpu.AMD_SPOOFS, {**amd_gpu.SAME_DIE_SPOOFS, **amd_gpu.CROSS_DIE_SPOOFS})

    def test_the_6650_xt_is_never_spoofed_because_it_works_in_the_field(self):
        cfg = {}
        self.assertEqual(policy._apply_amd_spoof(cfg, {"RX 6650 XT": card("73EF")}, D15), [])
        self.assertEqual(cfg, {})

    def test_lexa_rx_550_gets_the_baffin_id(self):
        cfg = {}
        self.assertEqual(policy._apply_amd_spoof(cfg, {"RX 550": card("699F")}, D15), [(PATH, "699F", "67FF")])
        self.assertEqual(cfg["DeviceProperties"]["Add"][PATH]["device-id"], bytes([0xFF, 0x67, 0, 0]))

    def test_a_card_the_user_turned_off_is_skipped(self):
        cfg = {}
        self.assertEqual(policy._apply_amd_spoof(cfg, {"RX 550": card("699F")}, D15, ["GPU: RX 550"]), [])
        self.assertEqual(cfg, {})

    def test_a_second_run_is_idempotent_and_keeps_one_entry(self):
        cfg = {}
        gpus = {"RX 550": card("699F")}
        policy._apply_amd_spoof(cfg, gpus, D15)
        self.assertEqual(policy._apply_amd_spoof(cfg, gpus, D15), [])
        self.assertEqual(list(cfg["DeviceProperties"]["Add"]), [PATH])

    def test_lexa_gets_its_spoof_on_macos_26_too_but_not_on_27(self):
        # macOS 26.7.1 keeps every Lexa path, so the macOS 15 spoof applies on 26; 27 has no Lexa evidence yet (control)
        self.assertEqual(policy._apply_amd_spoof({}, {"x": card("699F")}, D26), [(PATH, "699F", "67FF")])
        cfg = {}
        self.assertEqual(policy._apply_amd_spoof(cfg, {"x": card("699F")}, (26, 0, 0)), [])
        self.assertEqual(cfg, {})

    def test_an_nvidia_card_in_the_scan_means_no_spoof(self):
        cfg = {}
        gpus = {"a": card("699F"), "b": {"Device ID": "10DE-2684", "PCI Path": "PciRoot(0x0)/Pci(0x2,0x0)"}}
        self.assertEqual(policy._apply_amd_spoof(cfg, gpus, D15), [])

    def test_cards_that_need_nothing_or_have_no_path_are_untouched(self):
        cfg = {}
        gpus = {"native": card("73FF"), "polaris": card("67DF"), "nopath": card("699F", path="")}
        self.assertEqual(policy._apply_amd_spoof(cfg, gpus, D15), [])
        self.assertEqual(cfg, {})   # nothing to do means the config is not touched at all

    def test_a_non_amd_id_with_a_spoofable_number_is_not_spoofed(self):
        g = card("699F")
        g["Device ID"] = "10EC-699F"
        self.assertEqual(policy._apply_amd_spoof({}, {"x": g}, D15), [])

    def test_a_real_67ff_card_in_the_scan_stops_the_lexa_spoof(self):
        gpus = {"550": card("699F"), "560": card("67FF", path="PciRoot(0x0)/Pci(0x3,0x0)/Pci(0x0,0x0)")}
        self.assertEqual(policy._apply_amd_spoof({}, gpus, D15), [])

    def test_the_lexa_notice_names_the_macos_split(self):
        notes = amd_gpu.notes({"GPU": {"RX 550": card("699F")}})
        self.assertEqual(len(notes), 1)
        self.assertTrue(notes[0].startswith("Graphics:"))      # the Windows app only shows notices that start so
        self.assertIn("macOS 15", notes[0])
        self.assertIn("macOS 26", notes[0])


if __name__ == "__main__":
    unittest.main()
