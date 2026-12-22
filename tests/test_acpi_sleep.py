"""A DSDT that declares Method GPRW (and often UPRW) leaves USB wake sources armed under macOS, so the PC wakes the moment
it sleeps. The build renames each declaration and ships a table that answers for macOS. Synthetic tables only."""
import os
import platform
import plistlib
import tempfile
import unittest
import zipfile

from p1401 import acpi_sleep, dsdt_pass1 as d, validate
from tests.ocvalidate_run import run_validator


def pkg(op, body):
    return op + d._encode_pkglen(len(body)) + body


def table(sig, body, oem=b"ACRSYS  "):
    t = bytearray(sig + (36 + len(body)).to_bytes(4, "little") + b"\x02\x00" + b"ACRSYS" + oem +
                  (1).to_bytes(4, "little") + b"INTL" + (0x20200528).to_bytes(4, "little")) + body
    t[9] = (-sum(t)) & 0xFF
    return bytes(t)


GPRW = pkg(b"\x14", b"GPRW\x02" + b"\xa4\x00")                      # Method (GPRW, 2) { Return (Zero) }
UPRW = pkg(b"\x14", b"UPRW\x02" + b"\xa4\x00")
OTHER = pkg(b"\x14", b"FOO_\x00" + b"\xa4\x00")
ONE_ARG = pkg(b"\x14", b"GPRW\x01" + b"\xa4\x00")


def build(tables):
    t = tempfile.mkdtemp()
    acpi, out = os.path.join(t, "acpi"), os.path.join(t, "out")
    os.makedirs(acpi)
    os.makedirs(os.path.join(out, "EFI", "OC", "ACPI"))
    for name, data in tables.items():
        open(os.path.join(acpi, name), "wb").write(data)
    with open(os.path.join(out, "EFI", "OC", "config.plist"), "wb") as f:
        plistlib.dump({"ACPI": {"Add": [], "Patch": []}}, f)
    changes = acpi_sleep.apply(acpi, out)
    return out, changes, plistlib.load(open(os.path.join(out, "EFI", "OC", "config.plist"), "rb"))["ACPI"], acpi


class WakeMethods(unittest.TestCase):
    def test_a_dsdt_gprw_is_renamed_there_and_nowhere_else(self):
        dsdt = table(b"DSDT", GPRW + OTHER)
        out, changes, acpi, _ = build({"DSDT.aml": dsdt})
        (patch,) = acpi["Patch"]
        self.assertEqual(patch["TableSignature"], b"DSDT")
        self.assertEqual(patch["OemTableId"], b"ACRSYS  ")
        self.assertTrue(patch["Find"].startswith(b"\x14") and patch["Find"].endswith(b"GPRW"))
        self.assertEqual(patch["Replace"], patch["Find"][:-4] + b"XPRW")
        self.assertEqual(len(patch["Find"]), len(patch["Replace"]), "Find and Replace lengths are equal")
        self.assertEqual(dsdt.count(patch["Find"]), 1)
        self.assertEqual([e["Path"] for e in acpi["Add"]], ["SSDT-GPRW.aml"])
        self.assertEqual(changes[-1]["rule"], acpi_sleep.RULE)

    def test_the_shipped_table_declares_the_method_again_checksums_and_calls_the_original(self):
        out, _, acpi, _ = build({"DSDT.aml": table(b"DSDT", GPRW)})
        shim = open(os.path.join(out, "EFI", "OC", "ACPI", "SSDT-GPRW.aml"), "rb").read()
        self.assertEqual((int.from_bytes(shim[4:8], "little"), sum(shim) & 0xFF), (len(shim), 0))
        self.assertEqual(list(d.methods_defined(shim)), [(b"GPRW",)])
        self.assertIn(b"_OSI\x0dDarwin\x00", shim)
        self.assertTrue(shim.endswith(b"\xa4XPRWhi"), "falls through to the firmware's own method under its new name")
        self.assertEqual(shim.count(b"\x93\x68\x0a\x6d"), 1)     # USB wake source 0x6D
        self.assertEqual(shim.count(b"\x93\x68\x0a\x0d"), 1)     # USB wake source 0x0D

    # An iasl-free check of the External opcodes. To confirm with the real tool on a built table:
    #   iasl -d SSDT-GPRW.aml && grep -n External SSDT-GPRW.dsl
    # expected: External (_SB_.PCI0.XPRW, MethodObj)    // 2 Arguments   and   External (_SB_.PCI0, DeviceObj)
    # and the body reads Return (XPRW (Arg0, Arg1)), not "Return (XPRW)" followed by stray Arg0 Arg1.
    def test_the_original_method_is_declared_external_as_a_method_with_its_argument_count(self):
        from p1401 import acpi_shims  # noqa: PLC0415
        for method, renamed in ((b"GPRW", b"XPRW"), (b"UPRW", b"XURW")):
            for path in ((), (b"_SB_",), (b"_SB_", b"PCI0")):
                t = acpi_sleep.stub_table(method, renamed, path, 2)
                want = b"\x15" + acpi_shims._namepath(path + (renamed,)) + b"\x08\x02"        # External (path.NEW, MethodObj, 2)
                self.assertEqual(t.count(want), 1, (method, path))
                self.assertLess(t.index(want), t.index(b"\x14"), "External comes before the method")
                scope = b"\x15" + acpi_shims._namepath(path) + b"\x06\x00" if path else None   # External (path, DeviceObj)
                if scope:
                    self.assertEqual(t.count(scope), 1, (method, path))
                self.assertEqual((int.from_bytes(t[4:8], "little"), sum(t) & 0xFF), (len(t), 0))

    def test_the_method_external_carries_the_real_argument_count(self):
        from p1401 import acpi_shims  # noqa: PLC0415
        t = acpi_sleep.stub_table(b"GPRW", b"XPRW", (b"_SB_",), 3)
        self.assertEqual(t.count(b"\x15" + acpi_shims._namepath((b"_SB_", b"XPRW")) + b"\x08\x03"), 1)

    def test_a_method_inside_a_scope_is_replaced_in_that_scope(self):
        sb = pkg(b"\x10", b"\\_SB_" + GPRW)
        out, _, acpi, _ = build({"SSDT-1.aml": table(b"SSDT", sb)})
        shim = open(os.path.join(out, "EFI", "OC", "ACPI", "SSDT-GPRW.aml"), "rb").read()
        self.assertEqual(list(d.methods_defined(shim)), [(b"_SB_", b"GPRW")])
        self.assertEqual(acpi["Patch"][0]["TableSignature"], b"SSDT")

    def test_gprw_and_uprw_get_different_new_names_so_both_can_be_repaired(self):
        out, _, acpi, _ = build({"DSDT.aml": table(b"DSDT", GPRW + UPRW)})
        self.assertEqual(sorted(p["Replace"][-4:] for p in acpi["Patch"]), [b"XPRW", b"XURW"])
        self.assertEqual(sorted(e["Path"] for e in acpi["Add"]), ["SSDT-GPRW.aml", "SSDT-UPRW.aml"])
        uprw = open(os.path.join(out, "EFI", "OC", "ACPI", "SSDT-UPRW.aml"), "rb").read()
        self.assertTrue(uprw.endswith(b"\xa4XURWhi"))

    def test_a_machine_that_does_not_declare_it_is_not_touched(self):
        out, changes, acpi, _ = build({"DSDT.aml": table(b"DSDT", OTHER), "SSDT-1.aml": table(b"SSDT", OTHER)})
        self.assertEqual((changes, acpi["Patch"], acpi["Add"]), ([], [], []))
        self.assertEqual(os.listdir(os.path.join(out, "EFI", "OC", "ACPI")), [])

    def test_a_method_with_another_argument_count_is_not_touched(self):
        _, changes, acpi, _ = build({"DSDT.aml": table(b"DSDT", ONE_ARG)})
        self.assertEqual((changes, acpi["Patch"]), ([], []))

    def test_a_second_run_over_the_same_efi_adds_nothing_twice(self):
        out, _, first, acpi_dir = build({"DSDT.aml": table(b"DSDT", GPRW)})
        acpi_sleep.apply(acpi_dir, out)
        again = plistlib.load(open(os.path.join(out, "EFI", "OC", "config.plist"), "rb"))["ACPI"]
        self.assertEqual((len(again["Patch"]), len(again["Add"])), (1, 1))

    def test_a_table_the_walk_cannot_read_is_named_not_guessed(self):
        _, changes, acpi, _ = build({"DSDT.aml": table(b"DSDT", b"\x0f" + GPRW)})
        self.assertEqual(acpi["Patch"], [])
        self.assertEqual(len(changes), 1)
        self.assertIn("DSDT.aml", changes[0]["why"])


class WakeStubValidates(unittest.TestCase):
    def test_opencore_validator_accepts_the_patch_and_the_added_table(self):
        archive = os.environ.get("OPENCORE_TEST_ZIP", os.path.join(validate.CACHE, "OpenCore-1.0.8-RELEASE.zip"))
        if not os.path.isfile(archive):
            self.skipTest("The OpenCore 1.0.8 release archive is required for this check.")
        with zipfile.ZipFile(archive) as z:
            sample = plistlib.loads(z.read("Docs/Sample.plist"))
            name = {"Windows": "ocvalidate.exe", "Linux": "ocvalidate.linux"}.get(platform.system(), "ocvalidate")
            tool = z.read("Utilities/ocvalidate/" + name)
        _, _, acpi, _ = build({"DSDT.aml": table(b"DSDT", GPRW + UPRW)})
        sample["ACPI"]["Add"], sample["ACPI"]["Patch"] = list(acpi["Add"]), list(acpi["Patch"])
        t = tempfile.mkdtemp()
        cfg = os.path.join(t, "config.plist")
        open(cfg, "wb").write(plistlib.dumps(sample))
        r = run_validator(tool, cfg, 30)
        self.assertEqual([l for l in (r.stdout + r.stderr).splitlines() if "ACPI" in l], [])


if __name__ == "__main__":
    unittest.main()
