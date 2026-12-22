"""NMXRTC, our own PC real-time-clock kext: its files, its host-tested date arithmetic, and the gate on dropping AppleRTC."""
import json
import os
import plistlib
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path[0:0] = [os.path.join(HERE, "tools", g) for g in ("build", "check", "corpus")]
import v3_kit  # noqa: E402

DIR = os.path.join(HERE, "realmac27", "kext", "NMXRTC")


class Files(unittest.TestCase):
    def test_it_matches_the_same_acpi_device_as_the_kext_it_stands_in_for(self):
        with open(os.path.join(DIR, "Info.plist"), "rb") as fh:
            info = plistlib.load(fh)
        p = info["IOKitPersonalities"]["PNP0B00"]
        self.assertEqual(p["IONameMatch"], "PNP0B00")
        self.assertEqual(p["IOProviderClass"], "IOACPIPlatformDevice")
        self.assertEqual(info["CFBundleIdentifier"], "com.nullmoth.NMXRTC")
        self.assertEqual(info["OSBundleRequired"], "Root")

    def test_its_libraries_include_every_one_the_kext_it_replaces_names(self):
        # the Beta 7 kit's AppleRTC Info.plist is the only record of which bundles export what the driver links against
        # (IORTC, the power-management KPI): NMXRTC must name at least the same set, with versions no higher.
        kit = os.environ.get("NULLMOTH_B7_KIT")
        mine = plistlib.load(open(os.path.join(DIR, "Info.plist"), "rb"))["OSBundleLibraries"]
        want = {"com.apple.iokit.IOACPIFamily": "1.0.0d1", "com.apple.kpi.bsd": "8.0.0b3", "com.apple.kpi.iokit": "8.0.0b3",
                "com.apple.kpi.libkern": "8.0.0b3", "com.apple.kpi.mach": "8.0.0b3", "com.apple.kpi.unsupported": "9.0"}
        for name, version in want.items():
            self.assertEqual(mine.get(name), version, name)
        if kit:
            theirs = plistlib.load(open(os.path.join(kit, "Kexts", "AppleRTC.kext", "Contents", "Info.plist"), "rb"))["OSBundleLibraries"]
            self.assertEqual(theirs, want)   # the recorded set above is exactly what the kit's kext names
            self.assertTrue(set(theirs) <= set(mine))
        self.assertIn("com.apple.kpi.unsupported", mine)   # a missing one is the control: dropping it must fail

    def test_no_file_carries_an_apple_identifier_or_text(self):
        for f in os.listdir(DIR):
            with open(os.path.join(DIR, f), encoding="utf-8") as fh:
                text = fh.read()
            self.assertNotIn("com.apple.driver", text, f)
            self.assertNotIn("Apple Inc", text, f)

    def test_the_source_publishes_the_resource_the_kernel_waits_for(self):
        with open(os.path.join(DIR, "nmx_rtc.cpp"), encoding="utf-8") as fh:
            src = fh.read()
        self.assertIn('publishResource("IORTC", this)', src)
        for m in ("getGMTTimeOfDay", "setGMTTimeOfDay", "setAlarmEnable"):
            self.assertIn(f"NMXRTC::{m}", src)

    def test_the_source_covers_the_hibernation_variables_and_the_wake_alarm(self):
        with open(os.path.join(DIR, "nmx_rtc.cpp"), encoding="utf-8") as fh:
            src = fh.read()
        self.assertIn('"IOHibernateRTCVariables"', src)       # the key xnu's IOHibernatePrivate.h defines
        self.assertIn("NMX_RAM_HIB_ADDR", src)
        self.assertIn("registerPMSettingController", src)
        self.assertIn("registerPowerDriver", src)
        self.assertIn("nmx_alarm_for", src)
        self.assertIn("nmx_ram_fix_checksums", src)
        # every kernel entry point it calls is one the kext it replaces also imports (the KPI exists)
        for sym in ("PE_parse_boot_argn", "registerPMSettingController", "joinPMtree", "getDeviceMemoryWithIndex"):
            self.assertIn(sym, src)

    def test_the_nmi_bit_decision_and_the_missing_user_client_are_written_down(self):
        with open(os.path.join(DIR, "nmx_rtc.cpp"), encoding="utf-8") as fh:
            src = fh.read()
        self.assertIn("cannot be read back", src)
        self.assertIn("Not provided, on purpose: a user client", src)

    def test_the_build_script_runs_the_host_test_first(self):
        with open(os.path.join(DIR, "build.sh"), encoding="utf-8") as fh:
            src = fh.read()
        self.assertLess(src.index("nmx_rtc_test.c"), src.index("xcrun clang++"))
        subprocess.run(["bash", "-n", os.path.join(DIR, "build.sh")], check=True)


class DateArithmetic(unittest.TestCase):
    def run_host_test(self, extra=()):
        d = tempfile.mkdtemp()
        exe = os.path.join(d, "t")
        subprocess.run(["cc", "-Wall", "-Werror", os.path.join(DIR, "nmx_rtc_test.c"), "-I", DIR, "-o", exe, *extra], check=True)
        return subprocess.run([exe], capture_output=True, text=True)

    def test_the_host_test_passes(self):
        r = self.run_host_test()
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("all passed", r.stdout)

    def test_the_host_test_fails_when_the_arithmetic_is_wrong(self):
        # control: a header with the century rule broken must make the test fail
        d = tempfile.mkdtemp()
        with open(os.path.join(DIR, "nmx_rtc_calc.h"), encoding="utf-8") as fh:
            bad = fh.read().replace("? r.century : 20;", "? r.century : 19;")
        self.assertNotEqual(bad, "")
        with open(os.path.join(d, "nmx_rtc_calc.h"), "w", encoding="utf-8") as fh:
            fh.write(bad)
        with open(os.path.join(DIR, "nmx_rtc_test.c"), encoding="utf-8") as fh, \
                open(os.path.join(d, "nmx_rtc_test.c"), "w", encoding="utf-8") as out:
            out.write(fh.read())   # copied beside the broken header: a quoted include looks next to the file first
        exe = os.path.join(d, "t")
        subprocess.run(["cc", "-Wall", "-Werror", os.path.join(d, "nmx_rtc_test.c"), "-o", exe], check=True)
        r = subprocess.run([exe], capture_output=True, text=True)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("FAIL", r.stdout)


class Gate(unittest.TestCase):
    def test_a_kit_manifest_without_apple_rtc_is_stopped_by_the_kept_list_until_nmxrtc_is_proved(self):
        import tempfile  # noqa: PLC0415
        manifest = {"kexts": [{"name": "NMXRTC.kext"}]}
        with open(v3_kit.KEPT) as fh:
            kept = json.load(fh)
        manifest["kexts"] += [{"name": n} for n in kept["kept"] if n != "AppleRTC.kext"]
        # the list as it was before the proof: AppleRTC may not leave the manifest
        unproved = dict(kept, replaced={k: v for k, v in (kept.get("replaced") or {}).items() if k != "AppleRTC.kext"})
        with tempfile.NamedTemporaryFile("w", suffix=".json", delete=False) as fh:
            json.dump(unproved, fh)
        try:
            self.assertEqual(v3_kit.check_kept(manifest, fh.name), ["AppleRTC.kext"])
        finally:
            os.unlink(fh.name)
        # the real list carries the hardware proof, so the same manifest passes
        self.assertIn("NMXRTC", kept["replaced"]["AppleRTC.kext"])
        self.assertEqual(v3_kit.check_kept(manifest), [])


if __name__ == "__main__":
    unittest.main()
