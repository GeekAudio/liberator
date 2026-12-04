"""Hybrid-core Intel (Core Ultra and 12th/13th/14th-gen Core) stops at the kernel hand-off (EXITBS:START) with a
type-14 page fault. The build turns DevirtualiseMmio off (boot.efi faults on devirtualised MMIO), keeps the
CpuTopologyRebuild core re-map on laptops whose firmware hides the Hyper-Threading / E-core switch, and tells the
user which BIOS setting to change. Earlier Intel and AMD are left alone."""
import os
import plistlib
import tempfile
import unittest

from p1401 import engine, policy


def build(manufacturer, name, codename="", platform="", devirt=None, with_ctr=False):
    t = tempfile.mkdtemp()
    path = os.path.join(t, "config.plist")
    kernel_add = []
    if with_ctr:
        kernel_add.append({"BundlePath": "CpuTopologyRebuild.kext", "Enabled": True})
    booter_quirks = {}
    if devirt is not None:
        booter_quirks["DevirtualiseMmio"] = devirt
    cfg = {"NVRAM": {"Add": {}, "Delete": {}}, "Kernel": {"Add": kernel_add, "Patch": [], "Quirks": {}},
           "Booter": {"Quirks": booter_quirks, "MmioWhitelist": []}, "Misc": {}, "ACPI": {"Add": [], "Delete": []},
           "UEFI": {"Drivers": [], "Quirks": {}}, "PlatformInfo": {"Generic": {}}}
    with open(path, "wb") as f:
        plistlib.dump(cfg, f)
    res = engine.BuildResult(ok=True, out_dir=t, macos_version="24.6.0", hardware={
        "Motherboard": {"Name": "Board", "Chipset": "", "Platform": platform},
        "CPU": {"Manufacturer": manufacturer, "Processor Name": name, "Codename": codename}, "GPU": {}})
    changes = policy.apply(path, res, engine.Policy())
    with open(path, "rb") as f:
        return plistlib.load(f), changes


def devmmio(cfg):
    return cfg["Booter"]["Quirks"].get("DevirtualiseMmio")


def ctr_enabled(cfg):
    return any(k.get("BundlePath") == "CpuTopologyRebuild.kext" and k.get("Enabled") for k in cfg["Kernel"]["Add"])


def rules(changes):
    return {c["rule"] for c in changes}


class HybridIntelBoot(unittest.TestCase):
    # DevirtualiseMmio is forced off on laptops only (1401 #6, public laptop EFIs). Desktops did as well or better
    # with it on in the stick reports, and the Arrow Lake desktop that runs macOS boots with it on.
    def test_hybrid_laptops_turn_off_devirtualise_mmio(self):
        for name, code in (("12th Gen Intel(R) Core(TM) i7-12700H", "Alder Lake"), ("Intel(R) Core(TM) Ultra 9 275HX", "Arrow Lake"),
                           ("13th Gen Intel(R) Core(TM) i5-13650HX", "")):
            cfg, changes = build("Intel", name, code, platform="Laptop", devirt=True)
            self.assertFalse(devmmio(cfg), name)
            self.assertIn("hybrid-intel-devmmio", rules(changes), name)

    def test_hybrid_desktops_keep_the_engine_choice(self):
        for name, code in (("12th Gen Intel(R) Core(TM) i7-12700K", "Alder Lake"), ("14th Gen Intel(R) Core(TM) i9-14900K", "Raptor Lake")):
            for devirt in (True, False):
                cfg, changes = build("Intel", name, code, platform="Desktop", devirt=devirt)
                self.assertEqual(devmmio(cfg), devirt, name)
                self.assertNotIn("hybrid-intel-devmmio", rules(changes), name)

    def test_arrow_lake_desktop_gets_the_225f_setting(self):
        cfg, changes = build("Intel", "Intel(R) Core(TM) Ultra 5 225F", "Arrow Lake", platform="Desktop", devirt=False)
        self.assertTrue(devmmio(cfg))
        self.assertIn("arrow-lake-desktop-devmmio", rules(changes))
        cfg, changes = build("Intel", "Intel(R) Core(TM) Ultra 5 225F", "Arrow Lake", platform="Desktop", devirt=True)
        self.assertTrue(devmmio(cfg))
        self.assertNotIn("arrow-lake-desktop-devmmio", rules(changes))

    def test_every_hybrid_build_names_the_bios_switch(self):
        for name, code in (("12th Gen Intel(R) Core(TM) i5-12400F", "Alder Lake"),
                           ("Intel(R) Core(TM) Ultra 5 245KF", "Arrow Lake")):
            _, changes = build("Intel", name, code)
            note = next((c["after"] for c in changes if c["rule"] == "hybrid-intel-bios"), "")
            self.assertIn("Hyper-Threading", note)

    def test_laptop_bios_note_points_to_the_software_remap(self):
        _, changes = build("Intel", "Intel(R) Core(TM) Ultra 9 275HX", "Arrow Lake", platform="Laptop", with_ctr=True)
        note = next(c["after"] for c in changes if c["rule"] == "hybrid-intel-bios")
        self.assertIn("CpuTopologyRebuild", note)

    def test_arrow_lake_laptop_keeps_cpu_topology_rebuild(self):
        cfg, _ = build("Intel", "Intel(R) Core(TM) Ultra 9 275HX", "Arrow Lake", platform="Laptop", with_ctr=True)
        self.assertTrue(ctr_enabled(cfg))

    def test_arrow_lake_desktop_still_removes_cpu_topology_rebuild(self):
        cfg, changes = build("Intel", "Intel(R) Core(TM) Ultra 7 265KF", "Arrow Lake", platform="Desktop", with_ctr=True)
        self.assertFalse(ctr_enabled(cfg))
        self.assertIn("arrow-lake-ctr", rules(changes))

    def test_older_intel_is_left_alone(self):
        cfg, changes = build("Intel", "Intel(R) Core(TM) i7-9700K", "Coffee Lake", devirt=True, with_ctr=True)
        self.assertTrue(devmmio(cfg))
        self.assertTrue(ctr_enabled(cfg))
        self.assertNotIn("hybrid-intel-devmmio", rules(changes))
        self.assertNotIn("hybrid-intel-bios", rules(changes))

    def test_amd_is_left_alone(self):
        cfg, changes = build("AMD", "AMD Ryzen 7 7800X3D 8-Core Processor", "Raphael")
        self.assertNotIn("hybrid-intel-bios", rules(changes))



class HybridIntelGuide(unittest.TestCase):
    """policy.py turns DisableIoMapper on for every hybrid Intel build, and the guide used to list VT-d only when it was
    off, so these PCs were never told the BIOS step that got them past EXITBS:START (1401 #10, #11, #53, #58)."""
    def settings(self, name, code, iomapper):
        from p1401 import guide  # noqa: PLC0415
        report = {"CPU": {"Manufacturer": "Intel", "Processor Name": name, "Codename": code}, "Motherboard": {"Name": "Board"}, "GPU": {}}
        return {st.name: st for st in guide.bios_settings(report, {"Kernel": {"Quirks": {"DisableIoMapper": iomapper}}})}

    def test_hybrid_intel_is_told_to_turn_vt_d_off_even_with_disableiomapper(self):
        st = self.settings("Intel(R) Core(TM) Ultra 7 265K", "Arrow Lake", True)
        self.assertIn("VT-d", st)
        self.assertTrue(st["VT-d"].required)
        self.assertIn("X2APIC", st["VT-d"].if_missing)

    def test_older_intel_with_disableiomapper_still_skips_vt_d(self):
        self.assertNotIn("VT-d", self.settings("Intel(R) Core(TM) i7-9700K", "Coffee Lake", True))
        self.assertIn("VT-d", self.settings("Intel(R) Core(TM) i7-9700K", "Coffee Lake", False))


class HybridLaptopCtr(unittest.TestCase):
    """PLT-C2: 12th/13th-gen laptops with more than six cores get an explicit CpuTopologyRebuild re-map and no ctrsmt."""
    def laptop(self, name, code, cores, platform="Laptop", ctrsmt=False, spoof=True):
        import plistlib as pl
        t = tempfile.mkdtemp(); path = os.path.join(t, "config.plist")
        cfg = {"NVRAM": {"Add": {"7C436110-AB2A-4BBB-A880-FE41995C9F82": {"boot-args": "-v ctrsmt=full" if ctrsmt else "-v"}}, "Delete": {}},
               "Kernel": {"Add": [{"BundlePath": "CpuTopologyRebuild.kext", "Enabled": False}], "Patch": [], "Quirks": {},
                          "Emulate": ({"Cpuid1Data": bytes.fromhex("55060A00") + bytes(12), "Cpuid1Mask": bytes.fromhex("FFFFFFFF") + bytes(12)}
                                      if spoof else {})},
               "Booter": {"Quirks": {}, "MmioWhitelist": []}, "Misc": {}, "ACPI": {"Add": [], "Delete": []},
               "UEFI": {"Drivers": [], "Quirks": {}}, "PlatformInfo": {"Generic": {}}}
        pl.dump(cfg, open(path, "wb"))
        res = engine.BuildResult(ok=True, out_dir=t, macos_version="25.0.0", hardware={
            "Motherboard": {"Name": "B", "Chipset": "", "Platform": platform},
            "CPU": {"Manufacturer": "Intel", "Processor Name": name, "Codename": code, "Core Count": cores}, "GPU": {}})
        ch = policy.apply(path, res, engine.Policy())
        return pl.load(open(path, "rb")), rules(ch)

    def test_i5_12500h_gets_the_remap_and_loses_ctrsmt(self):
        cfg, r = self.laptop("12th Gen Intel(R) Core(TM) i5-12500H", "Alder Lake", "12", ctrsmt=True)
        self.assertTrue(ctr_enabled(cfg))
        self.assertTrue(cfg["Kernel"]["Quirks"]["ProvideCurrentCpuInfo"])
        self.assertNotIn("ctrsmt", str(cfg["NVRAM"]["Add"]))
        self.assertLessEqual({"hybrid-laptop-ctr", "hybrid-laptop-ctr-cpuinfo", "hybrid-laptop-ctrsmt"}, r)

    def test_an_unspoofed_12th_gen_laptop_is_untouched(self):
        cfg, r = self.laptop("12th Gen Intel(R) Core(TM) i5-12500H", "Alder Lake", "12", ctrsmt=True, spoof=False)
        self.assertFalse(ctr_enabled(cfg))
        self.assertIn("ctrsmt=full", str(cfg["NVRAM"]["Add"]))
        self.assertFalse({"hybrid-laptop-ctr", "hybrid-laptop-ctr-cpuinfo", "hybrid-laptop-ctrsmt"} & r)

    def test_negative_controls_leave_the_kext_off(self):
        for args in (("12th Gen Intel(R) Core(TM) i5-12500H", "Alder Lake", "12", "Desktop"),   # desktop
                     ("12th Gen Intel(R) Core(TM) i3-1215U", "Alder Lake", "6", "Laptop"),      # six cores or fewer
                     ("Intel(R) Core(TM) i7-9750H", "Coffee Lake", "12", "Laptop")):            # not 12th/13th gen
            cfg, r = self.laptop(*args)
            self.assertFalse(ctr_enabled(cfg), args)
            self.assertNotIn("hybrid-laptop-ctr", r, args)


if __name__ == "__main__":
    unittest.main()


class PantherLake(unittest.TestCase):
    """PLT-C4: Panther Lake (Core Ultra series 3) takes the Core Ultra branch: hybrid core rules and the VT-d guidance."""
    def test_panther_lake_is_hybrid_and_gets_the_core_ultra_iomapper_rule(self):
        self.assertTrue(policy.is_intel_hybrid({"Manufacturer": "Intel", "Codename": "Panther Lake", "Processor Name": "Intel(R) Core(TM) Ultra X9 388H"}))
        _, changes = build("Intel", "Intel(R) Core(TM) Ultra X9 388H", "Panther Lake", platform="Laptop", devirt=True)
        self.assertIn("hybrid-intel-bios", rules(changes))
        self.assertIn("core-ultra-iomapper", rules(changes))

    def test_a_non_hybrid_codename_is_not_swept_in(self):
        self.assertFalse(policy.is_intel_hybrid({"Manufacturer": "Intel", "Codename": "Coffee Lake", "Processor Name": "Intel(R) Core(TM) i7-9700K"}))


class PlatformNotes(unittest.TestCase):
    """PLT-C4: notes for X79, HEDT and Thunderbolt; they never change the config."""
    def notes(self, chipset, extra=None):
        t = tempfile.mkdtemp(); path = os.path.join(t, "config.plist")
        cfg = {"NVRAM": {"Add": {}, "Delete": {}}, "Kernel": {"Add": [], "Patch": [], "Quirks": {}}, "Booter": {"Quirks": {}, "MmioWhitelist": []},
               "Misc": {}, "ACPI": {"Add": [], "Delete": []}, "UEFI": {"Drivers": [], "Quirks": {}}, "PlatformInfo": {"Generic": {}}}
        plistlib.dump(cfg, open(path, "wb"))
        hw = {"Motherboard": {"Name": "B", "Chipset": chipset, "Platform": "Desktop"},
              "CPU": {"Manufacturer": "Intel", "Processor Name": "x", "Codename": "Haswell-E"}, "GPU": {}}
        hw.update(extra or {})
        res = engine.BuildResult(ok=True, out_dir=t, macos_version="24.6.0", hardware=hw)
        return rules(policy.apply(path, res, engine.Policy()))

    def test_x79_says_unsupported_hedt_says_untested_and_a_normal_board_says_nothing(self):
        self.assertIn("x79-unsupported-note", self.notes("X79"))
        self.assertIn("hedt-platform-note", self.notes("X299"))
        r = self.notes("Z690")
        self.assertFalse({"x79-unsupported-note", "hedt-platform-note", "thunderbolt-usbc-only"} & r)

    def test_thunderbolt_note_only_when_a_thunderbolt_device_is_in_the_report(self):
        self.assertIn("thunderbolt-usbc-only", self.notes("Z690", {"USB Controllers": {"USB4(TM) 主机路由器 (Microsoft)": {"Bus Type": "PCI", "Device ID": "1022-1668"}}}))
        self.assertNotIn("thunderbolt-usbc-only", self.notes("Z690"))
        # name variants seen across all 11,138 scans (1,562 have a USB4 host router): other locales, a space before (TM), a repeat suffix
        for nm in ("Enrutador de host USB4 (TM) (Microsoft)", "USB4 (TM) Host-Router (Microsoft)_#1", "Routeur h\u00f4te USB4(TM) (Microsoft)"):
            self.assertIn("thunderbolt-usbc-only", self.notes("Z690", {"USB Controllers": {nm: {"Device ID": "8086-463E"}}}), nm)
        # the only two "Thunderbolt" names in those scans are docks' USB audio devices in the Sound section: not a host controller
        self.assertNotIn("thunderbolt-usbc-only", self.notes("Z690", {"Sound": {"ThinkPad Thunderbolt 4 Dock USB Audio": {"Device ID": "17EF-30BB"}}}))
        # a plain USB host controller and an unrelated ACPI path that contains "USB4" are not Thunderbolt
        self.assertNotIn("thunderbolt-usbc-only", self.notes("Z690", {"USB Controllers": {"Intel(R) ICH9 Family USB Universal Host Controller - 2938": {"Device ID": "8086-2938"}}}))
        self.assertNotIn("thunderbolt-usbc-only", self.notes("Z690", {"System Devices": {"x": {"ACPI Path": "\\_SB.PCI0.USB4"}}}))

    def test_wrx_board_or_threadripper_pro_gets_the_untested_note_and_a_normal_amd_board_does_not(self):
        self.assertIn("wrx-untested-note", self.notes("WRX80", {"CPU": {"Manufacturer": "AMD", "Processor Name": "AMD Ryzen Threadripper PRO 5995WX", "Codename": "Chagall"}}))
        self.assertNotIn("wrx-untested-note", self.notes("X570", {"CPU": {"Manufacturer": "AMD", "Processor Name": "AMD Ryzen 9 5950X", "Codename": "Vermeer"}}))
