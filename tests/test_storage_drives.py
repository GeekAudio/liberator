"""macOS has no third-party NVMe driver, so some OEM drives never appear in the installer or stall the install, and
the person finds out only after the long download. The scan now records the drive models, and the build warns up
front and enables NVMeFix for the families a power-state fix helps. Earlier builds recorded no drive model at all."""
import os
import plistlib
import tempfile
import unittest

from p1401 import engine, policy, report, scan, storage_drives


def raw(*drives):
    return {"Storage Drives": {name: props for name, props in drives}}


class StorageDrivesSection(unittest.TestCase):
    def test_builds_the_section_from_get_disk_rows(self):
        rows = [{"Number": 0, "FriendlyName": "Samsung SSD 990 PRO 2TB", "Model": "Samsung SSD 990 PRO 2TB",
                 "BusType": "NVMe", "MediaType": "SSD", "Size": 2000000000000, "IsBoot": False, "IsSystem": True},
                {"Number": 1, "FriendlyName": "SanDisk Ultra", "Model": "", "BusType": "USB", "Size": 16000000000}]
        section = scan._storage_drives_section(rows)
        self.assertEqual(section["Disk 0"]["Model"], "Samsung SSD 990 PRO 2TB")
        self.assertEqual(section["Disk 0"]["Bus Type"], "NVMe")
        self.assertTrue(section["Disk 0"]["System"])
        self.assertEqual(section["Disk 1"]["Model"], "SanDisk Ultra")  # FriendlyName when Model is blank

    def test_a_row_without_a_model_is_skipped(self):
        self.assertEqual(scan._storage_drives_section([{"Number": 2, "BusType": "NVMe"}]), {})


class Classify(unittest.TestCase):
    def test_unseen_family_on_an_internal_drive_is_named(self):
        r = raw(("Disk 0", {"Model": "Samsung PM9C1a 512GB", "Bus Type": "NVMe"}))
        self.assertEqual(storage_drives.unseen_drives(r), ["Samsung PM9C1a"])
        self.assertFalse(storage_drives.any_supported_fixed_drive(r))

    def test_usb_is_never_the_target(self):
        r = raw(("Disk 0", {"Model": "Samsung PM9C1a", "Bus Type": "USB"}))
        self.assertEqual(storage_drives.unseen_drives(r), [])

    def test_a_second_internal_drive_leaves_a_target(self):
        r = raw(("Disk 0", {"Model": "Samsung PM9C1a", "Bus Type": "NVMe"}),
                ("Disk 1", {"Model": "WD Blue SN580", "Bus Type": "NVMe"}))
        self.assertTrue(storage_drives.any_supported_fixed_drive(r))

    def test_nvmefix_families(self):
        self.assertTrue(storage_drives.wants_nvmefix(raw(("Disk 0", {"Model": "Samsung SSD PM981 MZVLB", "Bus Type": "NVMe"}))))
        self.assertTrue(storage_drives.wants_nvmefix(raw(("Disk 0", {"Model": "SK hynix BC511 HFM256", "Bus Type": "NVMe"}))))

    def test_ordinary_retail_ssd_raises_nothing(self):
        r = raw(("Disk 0", {"Model": "Samsung SSD 990 PRO 2TB", "Bus Type": "NVMe"}))
        self.assertEqual(storage_drives.unseen_drives(r), [])
        self.assertFalse(storage_drives.wants_nvmefix(r))
        self.assertEqual(storage_drives.warning(r), "")

    def test_warning_names_the_drive_and_advises_another(self):
        w = storage_drives.warning(raw(("Disk 0", {"Model": "Samsung PM9C1a", "Bus Type": "NVMe"})))
        self.assertIn("PM9C1a", w)
        self.assertIn("different SSD", w)

    def test_an_unrecognized_model_is_still_captured_without_a_verdict(self):
        # A drive family the classifier does not know is recorded all the same, so a "no disk" log still names it and
        # the classifier does not claim a verdict it cannot back.
        r = raw(("Disk 0", {"Model": "UMIS RPJTJ512MGE1QDQ", "Bus Type": "NVMe"}))
        self.assertEqual(storage_drives.unseen_drives(r), [])
        self.assertFalse(storage_drives.wants_nvmefix(r))
        self.assertIn("Disk 0", r["Storage Drives"])


def build_with_drives(drives, nvmefix_entry=None):
    t = tempfile.mkdtemp()
    path = os.path.join(t, "config.plist")
    kernel_add = [nvmefix_entry] if nvmefix_entry else []
    cfg = {"NVRAM": {"Add": {}, "Delete": {}}, "Kernel": {"Add": kernel_add, "Patch": [], "Quirks": {}},
           "Booter": {"Quirks": {}, "MmioWhitelist": []}, "Misc": {}, "ACPI": {"Add": [], "Delete": []},
           "UEFI": {"Drivers": [], "Quirks": {}}, "PlatformInfo": {"Generic": {}}}
    with open(path, "wb") as f:
        plistlib.dump(cfg, f)
    res = engine.BuildResult(ok=True, out_dir=t, macos_version="24.6.0",
                             hardware={"CPU": {"Manufacturer": "Intel"}, "GPU": {}},
                             raw_hardware={"CPU": {"Manufacturer": "Intel"}, "GPU": {}, **raw(*drives)})
    changes = policy.apply(path, res, engine.Policy())
    with open(path, "rb") as f:
        return plistlib.load(f), changes


def rules(changes):
    return {c["rule"] for c in changes}


class PolicyStorage(unittest.TestCase):
    def test_nvmefix_family_enables_the_kext_and_warns(self):
        cfg, changes = build_with_drives(
            [("Disk 0", {"Model": "Samsung SSD PM981", "Bus Type": "NVMe"})],
            nvmefix_entry={"BundlePath": "NVMeFix.kext", "Enabled": False})
        self.assertTrue(any(k["BundlePath"] == "NVMeFix.kext" and k["Enabled"] for k in cfg["Kernel"]["Add"]))
        self.assertIn("storage-nvmefix", rules(changes))
        self.assertIn("storage-drive-warning", rules(changes))

    def test_unseen_family_warns_even_without_an_nvmefix_entry(self):
        _, changes = build_with_drives([("Disk 0", {"Model": "Samsung PM9C1a", "Bus Type": "NVMe"})])
        note = next(c["after"] for c in changes if c["rule"] == "storage-drive-warning")
        self.assertIn("PM9C1a", note)

    def test_ordinary_ssd_adds_no_storage_change(self):
        _, changes = build_with_drives([("Disk 0", {"Model": "WD Black SN850X", "Bus Type": "NVMe"})])
        self.assertNotIn("storage-nvmefix", rules(changes))
        self.assertNotIn("storage-drive-warning", rules(changes))


class PartNumberPrefixes(unittest.TestCase):
    """Windows reports OEM drives by part number, not marketing name. These strings are taken from uploaded reports;
    the verdict for each is the vendor's own part-number scheme."""

    def verdict(self, model):
        r = raw(("Disk 0", {"Model": model, "Bus Type": "NVMe"}))
        if storage_drives.unseen_drives(r):
            return "unseen"
        return "nvmefix" if storage_drives.wants_nvmefix(r) else "none"

    def test_pm9c1a_part_numbers_are_unseen(self):
        for m in ("MZVL2512HCJQ-00B00", "SAMSUNG MZVL2512HCJQ", "MZAL8512HDLU-00BL1"):
            self.assertEqual(self.verdict(m), "unseen", m)

    def test_known_panicking_models_are_warned_by_model_string(self):
        for model in ("Samsung SSD 9100 PRO 2TB", "WD_Green SN350 1TB", "XPG GAMMIX S70 BLADE", "ZHITAI TiPro7000 1TB",
                      "Sabrent Rocket 4 Plus 1TB", "GIGABYTE AG4512G", "CT500P310SSD8", "SSSTC CL1-8D128", "E2M2 64GB"):
            with self.subTest(model=model):
                r = raw(("Disk 0", {"Model": model, "Bus Type": "NVMe"}))
                self.assertTrue(storage_drives.panic_drives(r), model)
                self.assertIn("may panic", storage_drives.warning(r))

    def test_a_drive_with_no_model_name_is_warned_by_its_controller_pci_id(self):
        r = {"Storage Drives": {"Disk 0": {"Model": "NVMe disk", "Bus Type": "NVMe"}},
             "Storage Controllers": {"Standard NVM Express Controller": {"Device ID": "1D97-5216", "Bus Type": "PCI"}}}
        self.assertEqual(storage_drives.panic_drives(r), ["Longsys NVMe controller"])
        r["Storage Controllers"]["Standard NVM Express Controller"]["Device ID"] = "144D-A80A"   # Samsung 980: no panic
        self.assertEqual(storage_drives.panic_drives(r), [])

    def test_the_pm9a1_and_a_retail_drive_do_not_raise_the_panic_warning(self):
        for model in ("SAMSUNG MZVL2512HCLR-00BL2", "WD Black SN850X 1TB", "Samsung SSD 990 PRO 2TB"):
            r = raw(("Disk 0", {"Model": model, "Bus Type": "NVMe"}))
            self.assertEqual(storage_drives.panic_drives(r), [], model)
            self.assertNotIn("may panic", storage_drives.warning(r))

    def test_a_usb_stick_with_a_listed_model_is_never_the_target(self):
        r = raw(("Disk 1", {"Model": "Samsung SSD 9100 PRO", "Bus Type": "USB"}))
        self.assertEqual(storage_drives.panic_drives(r), [])

    def test_a_panic_drive_and_a_pm991_both_warn_and_nvmefix_still_applies(self):
        r = raw(("Disk 0", {"Model": "SAMSUNG MZVLQ512HALU", "Bus Type": "NVMe"}),
                ("Disk 1", {"Model": "XPG GAMMIX S70 BLADE", "Bus Type": "NVMe"}))
        w = storage_drives.warning(r)
        self.assertIn("XPG GAMMIX S70", w)
        self.assertIn("NVMeFix", w)

    def test_pm9a1_on_the_same_mzvl2_prefix_is_not_flagged(self):
        # PM9A1 (MZVL2...HCLR/HDLU) boots; only the HCJQ suffix is PM9C1a. The prefix alone must not condemn it.
        for m in ("MZVL21T0HCLR-00B00", "MZVL21T0HDLU"):
            self.assertEqual(self.verdict(m), "none", m)

    def test_nvmefix_part_numbers(self):
        for m in ("SAMSUNG MZVLB512HBJQ-000L7", "MZVLB256HBHQ",       # PM981
                  "MZALQ512HBLU-00BL1", "MZVLQ512", "PM991a",          # PM991
                  "MZ1LB960HAJQ", "MZQLB1T9HAJR",                      # PM983
                  "MTFDKBA512TFH", "MTFDHBA256", "Micron 2450",        # Micron
                  "HFS512GEJ9X125N", "HFM512GD3JX013N",                # SK hynix
                  "KBG40ZNS512G", "KBG50ZNV512G", "KXG60ZNV512G"):     # Kioxia
            self.assertEqual(self.verdict(m), "nvmefix", m)

    def test_filesystem_and_retail_strings_are_not_matched(self):
        # HFSPLUS is the file system, not an SK hynix part; the prefix needs a digit, so it is excluded.
        for m in ("HFSPLUS", "Microsoft HFSPLUS volume", "Samsung SSD 990 PRO 2TB", "WD Blue SN580"):
            self.assertEqual(self.verdict(m), "none", m)


class ReportCarries(unittest.TestCase):
    def test_diagnostic_hardware_includes_storage_drives(self):
        rep = {"Storage Drives": {"Disk 0": {"Model": "Samsung PM9C1a", "Bus Type": "NVMe", "Size": 512000000000}}}
        out = report.diagnostic_hardware(rep)
        self.assertEqual(out["Storage Drives"][0]["Model"], "Samsung PM9C1a")


class PanicDrives(unittest.TestCase):
    def test_each_listed_model_warns_without_blocking_or_enabling_nvmefix(self):
        for model, label in (("Samsung SSD 9100 PRO 2TB", "Samsung SSD 9100 PRO"), ("WD_Green SN350 1TB", "WD Green SN350"),
                             ("XPG GAMMIX S70 BLADE", "XPG GAMMIX S70"), ("ZHITAI TiPro7000 1TB", "ZHITAI TiPro7000"),
                             ("Sabrent Rocket 4 Plus", "Sabrent Rocket 4 Plus"), ("GIGABYTE AG4512G1TB", "GIGABYTE AG4512G"),
                             ("CT500P310SSD8", "Crucial P310"), ("SSSTC CL1-8D128", "SSSTC CL1"), ("E2M2 64GB", "E2M2")):
            r = raw(("Disk 0", {"Model": model, "Bus Type": "NVMe"}))
            self.assertEqual(storage_drives.panic_drives(r), [label], model)
            self.assertIn("may panic", storage_drives.warning(r), model)
            self.assertFalse(storage_drives.wants_nvmefix(r), model)
            self.assertEqual(storage_drives.unseen_drives(r), [], model)

    def test_working_drives_do_not_warn(self):
        for model in ("Samsung SSD 990 PRO 2TB", "Samsung MZVL21T0HCLR-00BL7", "WD_BLACK SN850X 1TB", "Crucial P3 Plus"):
            r = raw(("Disk 0", {"Model": model, "Bus Type": "NVMe"}))
            self.assertEqual(storage_drives.panic_drives(r), [], model)
            self.assertNotIn("may panic", storage_drives.warning(r), model)

    def test_a_usb_stick_is_never_the_target(self):
        r = raw(("Disk 1", {"Model": "Samsung SSD 9100 PRO", "Bus Type": "USB"}))
        self.assertEqual(storage_drives.panic_drives(r), [])

    def test_two_listed_drives_both_named_once(self):
        r = raw(("Disk 0", {"Model": "XPG GAMMIX S70 BLADE", "Bus Type": "NVMe"}),
                ("Disk 1", {"Model": "XPG GAMMIX S70 BLADE", "Bus Type": "NVMe"}),
                ("Disk 2", {"Model": "E2M2 64GB", "Bus Type": "NVMe"}))
        self.assertEqual(storage_drives.panic_drives(r), ["XPG GAMMIX S70", "E2M2"])


if __name__ == "__main__":
    unittest.main()
