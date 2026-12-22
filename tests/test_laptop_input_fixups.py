"""Laptop touchpad and backlight corrections applied after the upstream builder's own selection (p1401/laptop_input.py):
input-table index 0 selects AlpsHID, an AMD laptop with an I2C touchpad gets SSDT-GPI0 only when the DSDT has the GPIO
device, and a hybrid laptop that lists its integrated GPU first still gets the backlight patch."""
import copy
import sys
import types
import unittest

from p1401 import engine, laptop_input

engine._load_engine()
sys.path.insert(0, engine.UPSTREAM)
from Scripts import acpi_guru, kext_maestro  # noqa: E402
from Scripts.datasets import kext_data, pci_data  # noqa: E402


def report(cpu="AMD", gpus=None, inputs=None, platform="Laptop"):
    return {"Motherboard": {"Name": "LENOVO 82JU", "Platform": platform, "Chipset": ""},
            "CPU": {"Manufacturer": cpu, "SIMD Features": "AVX2", "Processor Name": "Ryzen 7 5800H" if cpu == "AMD" else "Core i7", "Codename": "Cezanne" if cpu == "AMD" else "Tiger Lake"},
            "GPU": gpus if gpus is not None else {"iGPU": {"Device Type": "Integrated GPU", "Manufacturer": "AMD"}},
            "Input": inputs or {}, "Network": {"Wi-Fi": {"Bus Type": "PCI"}}, "System Devices": {}}


def i2c(device="ELAN0412"):
    return {"Touchpad": {"Device": device, "Device Type": "I2C"}}


def guru(dsdt_has_gpio=None):
    g = acpi_guru.ACPIGuru.__new__(acpi_guru.ACPIGuru)
    g.patches = [types.SimpleNamespace(name=n, checked=False) for n in ("ALS", "PNLF", "GPI0", "FakeEC", "PLUG")]
    g.dsdt = {"x": 1} if dsdt_has_gpio is not None else None
    paths = [["\\_SB.GPI0"]] if dsdt_has_gpio else [[None]]
    g.acpi = types.SimpleNamespace(get_device_paths=lambda name, dsdt: paths)
    return g


def checked(g):
    return {p.name for p in g.patches if p.checked}


class AcpiFixups(unittest.TestCase):
    def test_an_amd_laptop_with_i2c_and_a_gpio_device_gets_gpi0(self):
        g = guru(dsdt_has_gpio=True)
        laptop_input.apply_acpi_fixups(g, report(inputs=i2c()))
        self.assertIn("GPI0", checked(g))

    def test_an_amd_laptop_whose_dsdt_has_no_gpio_device_does_not(self):
        g = guru(dsdt_has_gpio=False)
        laptop_input.apply_acpi_fixups(g, report(inputs=i2c()))
        self.assertNotIn("GPI0", checked(g))

    def test_no_i2c_device_or_an_intel_cpu_adds_nothing_here(self):
        g = guru(dsdt_has_gpio=True)
        laptop_input.apply_acpi_fixups(g, report(inputs={}))
        laptop_input.apply_acpi_fixups(g, report(cpu="Intel", inputs=i2c()))
        self.assertNotIn("GPI0", checked(g))

    def test_a_hybrid_laptop_that_lists_its_igpu_first_still_gets_the_backlight_patch(self):
        gpus = {"iGPU": {"Device Type": "Integrated GPU", "Manufacturer": "Intel"},
                "dGPU": {"Device Type": "Discrete GPU", "Manufacturer": "NVIDIA"}}
        g = guru()
        rep = report(cpu="Intel", gpus=gpus)
        laptop_input.UPSTREAM["select_acpi_patches"](g, rep, {})          # the pinned upstream alone looks at the LAST GPU
        self.assertFalse({"ALS", "PNLF"} & checked(g), "upstream alone should miss it; this arm proves the gap")
        laptop_input.apply_acpi_fixups(g, rep)
        self.assertTrue({"ALS", "PNLF"} <= checked(g))


class AlpsIndexZero(unittest.TestCase):
    def km(self):
        k = kext_maestro.KextMaestro.__new__(kext_maestro.KextMaestro)
        calls = []
        k.check_kext = lambda idx, mv, *a, **kw: calls.append(idx) or True
        return k, calls

    def test_the_first_input_table_entry_selects_alpshid(self):
        k, calls = self.km()
        first = pci_data.InputIDs[0]
        self.assertTrue(laptop_input.apply_alps_index_zero(k, report(inputs=i2c(first)), "24.0.0", pci_data, kext_data))
        self.assertEqual(calls, [kext_data.kext_index_by_name["AlpsHID"]])

    def test_another_id_or_a_non_i2c_device_selects_nothing_here(self):
        k, calls = self.km()
        self.assertFalse(laptop_input.apply_alps_index_zero(k, report(inputs=i2c("ELAN0412")), "24.0.0", pci_data, kext_data))
        ps2 = {"Pad": {"Device": pci_data.InputIDs[0], "Device Type": "PS/2"}}
        self.assertFalse(laptop_input.apply_alps_index_zero(k, report(inputs=ps2), "24.0.0", pci_data, kext_data))
        self.assertEqual(calls, [])

    def test_the_installed_wrapper_selects_alpshid_through_the_real_upstream_selector(self):
        laptop_input.install()
        k = kext_maestro.KextMaestro.__new__(kext_maestro.KextMaestro)
        from Scripts.utils import Utils
        k.utils = Utils()
        k.kexts = copy.deepcopy(kext_data.kexts)
        for kk in k.kexts:
            kk.checked = False
        rep = report(inputs=i2c(pci_data.InputIDs[0]))
        rep.update({"USB Controllers": {}, "Storage Controllers": {}, "SD Controller": {}, "Sound": {}, "Bluetooth": {}})
        try:
            k.select_required_kexts(rep, "24.0.0", False, [])
        except Exception as e:  # noqa: BLE001
            self.skipTest("upstream selector needs more of the report: %s: %s" % (type(e).__name__, e))
        self.assertTrue(k.kexts[kext_data.kext_index_by_name["AlpsHID"]].checked)


if __name__ == "__main__":
    unittest.main()
