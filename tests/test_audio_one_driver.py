"""macOS 26 and later audio: NMXAudio is the default and leaves SIP on; VoodooHDA is an explicit fallback that lowers SIP
and switches NMXAudio off, so exactly one driver binds the controller."""
import os
import plistlib
import tempfile
import unittest

from p1401 import engine, policy


def build(tahoe_audio=None, macos="25.0.0"):
    t = tempfile.mkdtemp()
    path = os.path.join(t, "config.plist")
    cfg = {"NVRAM": {"Add": {policy.BOOT: {"boot-args": "-v", "csr-active-config": bytes.fromhex("030A0000")}}, "Delete": {}},
           "Kernel": {"Add": [], "Patch": [], "Quirks": {}}, "Booter": {"Quirks": {}, "MmioWhitelist": []}, "Misc": {},
           "ACPI": {"Add": []}, "UEFI": {"Drivers": [], "Quirks": {}}, "PlatformInfo": {"Generic": {}}, "DeviceProperties": {"Add": {}}}
    with open(path, "wb") as f:
        plistlib.dump(cfg, f)
    res = engine.BuildResult(ok=True, out_dir=t, macos_version=macos, hardware={
        "Motherboard": {"Name": "B", "Chipset": ""}, "CPU": {"Manufacturer": "Intel", "Processor Name": "i5", "Codename": ""},
        "GPU": {}, "Network": {}}, decisions=[engine.Decision("Select audio kext for your system:", "2", "")])
    pol = engine.Policy() if tahoe_audio is None else engine.Policy(tahoe_audio=tahoe_audio)
    changes = policy.apply(path, res, pol)
    with open(path, "rb") as f:
        return plistlib.load(f)["NVRAM"]["Add"][policy.BOOT], [c["rule"] for c in changes]


class AudioOneDriver(unittest.TestCase):
    def test_the_default_on_macos_26_is_nmxaudio_with_sip_on_and_nmxaudio_not_switched_off(self):
        nv, rules = build()
        self.assertEqual(nv["csr-active-config"], bytes(4))
        self.assertNotIn("nmxaudio=0", nv["boot-args"].split())
        self.assertNotIn("audio-one-driver", rules)

    def test_choosing_voodoohda_lowers_sip_and_switches_nmxaudio_off(self):
        nv, rules = build("voodoohda")
        self.assertEqual(nv["csr-active-config"], policy.SIP_VOODOOHDA)
        self.assertIn("nmxaudio=0", nv["boot-args"].split())
        self.assertIn("audio-one-driver", rules)

    def test_a_second_build_does_not_repeat_the_off_switch(self):
        nv, _ = build("voodoohda")
        self.assertEqual(nv["boot-args"].split().count("nmxaudio=0"), 1)

    def test_applealc_keeps_nmxaudio_untouched_and_macos_15_never_lowers_sip_for_audio(self):
        nv, _ = build("applealc")
        self.assertNotIn("nmxaudio=0", nv["boot-args"].split())
        nv, _ = build("voodoohda", macos="24.6.0")
        self.assertEqual(nv["csr-active-config"], bytes(4))
        self.assertNotIn("nmxaudio=0", nv["boot-args"].split())

class IntelBE200HeFlag(unittest.TestCase):
    """WIF-W1: itlwm_he=1 rides with the BE200 Wi-Fi kext and never goes onto a machine without it."""
    def run_with(self, kexts):
        import plistlib, tempfile, os
        t = tempfile.mkdtemp(); path = os.path.join(t, "config.plist")
        cfg = {"NVRAM": {"Add": {policy.BOOT: {"boot-args": "-v", "csr-active-config": bytes(4)}}, "Delete": {}},
               "Kernel": {"Add": kexts, "Patch": [], "Quirks": {}}, "Booter": {"Quirks": {}, "MmioWhitelist": []}, "Misc": {},
               "ACPI": {"Add": []}, "UEFI": {"Drivers": [], "Quirks": {}}, "PlatformInfo": {"Generic": {}}, "DeviceProperties": {"Add": {}}}
        with open(path, "wb") as f:
            plistlib.dump(cfg, f)
        res = engine.BuildResult(ok=True, out_dir=t, macos_version="25.0.0", hardware={
            "Motherboard": {"Name": "B", "Chipset": ""}, "CPU": {"Manufacturer": "Intel", "Processor Name": "i5", "Codename": ""},
            "GPU": {}, "Network": {}}, decisions=[])
        changes = policy.apply(path, res, engine.Policy())
        with open(path, "rb") as f:
            return plistlib.load(f)["NVRAM"]["Add"][policy.BOOT]["boot-args"].split(), [c["rule"] for c in changes]

    def test_with_the_be200_kext_the_flag_is_added(self):
        args, rules = self.run_with([{"BundlePath": "AirportItlwm-Tahoe-BE200.kext", "Enabled": True}])
        self.assertIn("itlwm_he=1", args)
        self.assertIn("itlwm-he-bootarg", rules)

    def test_without_it_or_with_it_disabled_there_is_no_flag(self):
        for kexts in ([], [{"BundlePath": "AirportItlwm-Tahoe-BE200.kext", "Enabled": False}],
                      [{"BundlePath": "AirportItlwm.kext", "Enabled": True}]):
            args, rules = self.run_with(kexts)
            self.assertNotIn("itlwm_he=1", args)
            self.assertNotIn("itlwm-he-bootarg", rules)



if __name__ == "__main__":
    unittest.main()
