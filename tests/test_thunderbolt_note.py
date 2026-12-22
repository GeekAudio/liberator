"""A PC with a Thunderbolt/USB4 controller gets a plain note before the build (macOS has no driver for it in this build:
USB-C ports work as USB, Thunderbolt-only devices do not appear) and no config change. A PC without one gets nothing.
The device names come from uploaded reports (English and Chinese Windows)."""
import unittest

from p1401 import thunderbolt
from tests.test_storage_drives import build_with_drives, rules
from p1401 import policy, engine


def usb(*names):
    return {"USB Controllers": {n: {"Device ID": "8086-463E", "Bus Type": "PCI"} for n in names}}


class ThunderboltNote(unittest.TestCase):
    def test_a_usb4_host_router_is_found_by_name(self):
        self.assertEqual(thunderbolt.controllers(usb("USB4(TM) Host Router (Microsoft)")), ["USB4(TM) Host Router (Microsoft)"])

    def test_the_chinese_windows_name_is_found(self):
        self.assertEqual(len(thunderbolt.controllers(usb("USB4(TM) 主机路由器 (Microsoft)"))), 1)

    def test_a_duplicate_suffix_is_one_controller(self):
        raw = usb("USB4(TM) Host Router (Microsoft)", "USB4(TM) Host Router (Microsoft)_#1")
        self.assertEqual(len(thunderbolt.controllers(raw)), 1)

    def test_a_plain_usb_controller_is_not_a_thunderbolt_controller(self):
        self.assertEqual(thunderbolt.controllers(usb("Intel(R) USB 3.20 eXtensible Host Controller - 1.20 (Microsoft)")), [])
        self.assertEqual(thunderbolt.note(usb("Intel(R) USB 3.20 eXtensible Host Controller - 1.20 (Microsoft)")), "")

    def test_the_acpi_path_finds_a_controller_with_a_generic_name(self):
        raw = {"USB Controllers": [{"name": "PCI Express Root Port", "ACPI Path": "\\_SB.PC00.RP17.PXSX.TBDH.NHI4"}]}
        self.assertEqual(len(thunderbolt.controllers(raw)), 1)

    def test_the_xhci_next_to_it_is_not_one(self):
        raw = {"USB Controllers": [{"name": "USB xHCI", "ACPI Path": "\\_SB.PC00.TXHC"}]}
        self.assertEqual(thunderbolt.controllers(raw), [])

    def test_an_old_ich9_usb_controller_whose_acpi_path_ends_in_usb4_is_not_one(self):
        # field corpus: 18 Dell laptops list an ICH9 UHCI at \\_SB.PCI0.USB4; the word USB4 there is only a bus slot name
        raw = {"USB Controllers": [{"name": "Intel(R) ICH9 Family USB Universal Host Controller - 2937",
                                    "ACPI Path": "\\_SB.PCI0.USB4", "Device ID": "8086-2937"}]}
        self.assertEqual(thunderbolt.controllers(raw), [])

    def test_no_section_and_odd_shapes_give_nothing(self):
        for raw in (None, {}, {"USB Controllers": None}, {"USB Controllers": 5}, {"USB Controllers": [5, "x"]}):
            self.assertEqual(thunderbolt.controllers(raw), [])

    def test_the_build_lists_the_note_and_changes_no_setting(self):
        import os, plistlib, tempfile
        t = tempfile.mkdtemp()
        path = os.path.join(t, "config.plist")
        base = {"NVRAM": {"Add": {}, "Delete": {}}, "Kernel": {"Add": [], "Patch": [], "Quirks": {}},
                "Booter": {"Quirks": {}, "MmioWhitelist": []}, "Misc": {}, "ACPI": {"Add": [], "Delete": []},
                "UEFI": {"Drivers": [], "Quirks": {}}, "PlatformInfo": {"Generic": {}}}
        with open(path, "wb") as f:
            plistlib.dump(base, f)
        res = engine.BuildResult(ok=True, out_dir=t, macos_version="24.6.0", hardware={"CPU": {"Manufacturer": "Intel"}, "GPU": {}},
                                 raw_hardware={"CPU": {"Manufacturer": "Intel"}, "GPU": {}, **usb("USB4(TM) Host Router (Microsoft)")})
        changes = policy.apply(path, res, engine.Policy())
        self.assertIn("thunderbolt-usbc-only", rules(changes))
        note = next(c["after"] for c in changes if c["rule"] == "thunderbolt-usbc-only")
        self.assertIn("ordinary USB", note)
        with open(path, "rb") as f:
            self.assertEqual(plistlib.load(f)["Kernel"]["Add"], [])

    def test_a_pc_without_one_has_no_such_change(self):
        _, changes = build_with_drives([("Disk 0", {"Model": "WD Black SN850X", "Bus Type": "NVMe"})])
        self.assertNotIn("thunderbolt-usbc-only", rules(changes))


if __name__ == "__main__":
    unittest.main()
