"""Every notice that says macOS cannot drive something names a route or a part that works (APL-AF5)."""
import os
import re
import sys
import unittest

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
from p1401 import engine, legacy, netsupport, nullmoth, unsupported  # noqa: E402

# What counts as a route or a part: a named card, adapter, chip family, driver or a stated way round.
PARTS = re.compile(r"AX2\d\d|BE200|RTL8153|AX88179|USB (?:Ethernet|Bluetooth|audio|card reader|keyboard|Wi-Fi|tethering|ports)|"
                   r"Broadcom|card reader|Ethernet|NullMoth driver|Radeon RX|RX 6000|GeForce|RTX|WTLWireless|"
                   r"another drive|another SSD|SATA|password|motherboard|other controllers|Pick (?:macOS|OS X)|"
                   r"Pick the other macOS|Review firmware prerequisites|basic display|jacks|USB", re.I)
WORDS = re.compile(r"no macOS driver|not supported|unsupported|cannot run|cannot continue|will not work|cannot use|cannot read", re.I)


def report():
    return {
        "Network": {"Intel BE200": {"Device ID": "8086-272B"}, "Realtek PCIe GbE": {"Device ID": "10EC-8125"}},
        "Bluetooth": {"Odd BT": {"Device ID": "1234-0001"}},
        "SD Controller": {"Reader": {"Device ID": "1217-8520"}},
        "Storage Controllers": {"Bad NVMe": {"Device ID": "1234-0002"}},
        "Sound": {"HDMI audio": {"Device ID": "10DE-1AEF"}, "Codec": {"Device ID": "8086-1111"}},
        "Input": {"Touch": {"Device ID": "1234-0003"}},
        "USB Controllers": {"Odd xHCI": {"Device ID": "1234-0004"}},
        "GPU": {"Old card": {"Device ID": "1002-7550", "Compatibility": (None, None)}},
        "Biometric": {"Fingerprint": {"Device ID": "06CB-00BD"}},
    }


class EveryNoticeNamesARoute(unittest.TestCase):
    def test_every_device_notice_names_a_route_or_a_part(self):
        rep = report()
        disabled = {f"{sec}: {name}": dict(props) for sec, devs in rep.items() for name, props in devs.items()}
        notes = unsupported.notes(rep, disabled, {}, "25.0.0")
        self.assertGreaterEqual(len(notes), 9)
        for n in notes:
            self.assertRegex(n, PARTS, n)

    def test_the_checker_itself_fires_on_a_notice_with_no_route(self):
        self.assertIsNone(PARTS.search("Widget: Foo has no macOS driver."))

    def test_the_wifi_notice_names_the_card_to_buy(self):
        rep = {"Network": {"Intel BE200": {"Device ID": "8086-272B"}}}
        n = unsupported.notes(rep, {"Network: Intel BE200": {"Device ID": "8086-272B"}}, {}, "25.0.0")[0]
        self.assertIn("AX200", n)

    def test_the_mediatek_wifi_notice_names_a_card_and_the_driver_route(self):
        ids = sorted(set(netsupport.MEDIATEK_WIFI_IDS) - set(netsupport.MEDIATEK_WIFI_KEXT_IDS))
        self.assertTrue(ids)
        src = open(os.path.join(HERE, "p1401", "netsupport.py")).read()
        text = src[src.index('"MediaTek Wi-Fi: this card (RZ616'):][:600]
        self.assertRegex(text, r"AX200")
        self.assertRegex(text, r"WTLWireless")
        self.assertNotIn("offline installer", text)

    def test_the_engine_stop_leads_and_the_no_gpu_error_name_parts(self):
        for key, lead in engine.STOP_LEADS:
            self.assertRegex(lead, PARTS, key)
        src = open(os.path.join(HERE, "p1401", "engine.py")).read()
        text = src[src.index('"No graphics card in this PC works'):][:700]
        self.assertRegex(text, r"Radeon RX 6000")
        self.assertRegex(text, r"GeForce GTX 16")

    def test_the_basic_display_note_names_the_cards_that_give_acceleration(self):
        self.assertRegex(nullmoth.BASIC_NOTE, r"AMD RX 6000.*NVIDIA")

    def test_legacy_refusals_name_the_release_that_works(self):
        ryzen = {"CPU": {"Manufacturer": "AMD"}}
        with self.assertRaises(legacy.LegacyRefused) as caught:
            legacy.check_hardware(ryzen, 16)
        self.assertRegex(str(caught.exception), r"Pick macOS 10\.13")

    def test_every_notice_with_unsupported_words_in_the_user_facing_modules_has_a_part(self):
        # the strings in the two notice modules that say a device does not work: each must carry a part or route
        for path in ("unsupported.py", "netsupport.py"):
            src = open(os.path.join(HERE, "p1401", path)).read()
            for m in re.finditer(r'(?:f?"[^"\n]*(?:"\s*\n\s*f?"[^"\n]*)*")', src):
                text = m.group(0)
                if WORDS.search(text) and "def " not in text and len(text) > 60 and "#" not in text[:2]:
                    if re.search(r"notices\.append|return \(|out\.append|text", src[max(0, m.start() - 120):m.start()]):
                        self.assertRegex(text, PARTS, text[:100])


    def test_the_mac_and_windows_app_strings_that_say_unsupported_name_a_route_or_a_part(self):
        words = re.compile(r'"[^"\n]*(?:not supported|unsupported|no macOS driver|cannot run)[^"\n]*"', re.I)
        route = re.compile(PARTS.pattern + r"|guide|GTX 16", re.I)
        seen = 0
        for sub in ("mac/Sources", "windows/App"):
            for here, _, files in os.walk(os.path.join(HERE, sub)):
                for f in files:
                    if not f.endswith((".swift", ".cs")) or f == "PackageVerification.cs":
                        continue
                    with open(os.path.join(here, f), encoding="utf-8") as fh:
                        for line in fh:
                            if line.lstrip().startswith(("//", "*", "///")) or '["outcome"]' in line:
                                continue   # a comparison with an outcome name, not text a user reads
                            for m in words.finditer(line):
                                seen += 1
                                self.assertRegex(line, route, f"{f}: {m.group(0)[:100]}")
        # control: the checker finds a planted bad string and rejects it
        planted = 'let x = "Widget is not supported"'
        self.assertTrue(words.search(planted) and not route.search(planted))
        self.assertTrue(words.search('"older than Turing (not supported)"'))

    def test_the_arm_installer_exit_four_text_names_the_step_that_failed(self):
        with open(os.path.join(HERE, "mac", "Sources", "ArmApps.swift")) as fh:
            src = fh.read()
        self.assertNotIn("the translator cannot run on this Mac", src)
        self.assertIn("code generator (an Intel program) does not run on this Mac", src)

    def test_the_gpu_generation_label_no_longer_says_only_not_supported(self):
        with open(os.path.join(HERE, "mac", "Sources", "GpuFacts.swift")) as fh:
            self.assertNotIn('"older than Turing (not supported)"', fh.read())


if __name__ == "__main__":
    unittest.main()
