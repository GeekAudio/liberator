"""Intel Bluetooth on macOS 26.5 and later is fetched from the lshbluesky 2.5.3 release with BlueToolFixup 2.7.5."""
import types
import unittest

from p1401 import bluetooth_pins, licenses


def ocpe(*checked):
    names = ("IntelBluetoothFirmware", "IntelBTPatcher", "IntelBluetoothInjector", "BlueToolFixup", "Lilu")
    return types.SimpleNamespace(k=types.SimpleNamespace(kexts=[
        types.SimpleNamespace(name=n, checked=n in checked, download_info=None) for n in names]))


def info(o):
    return {k.name: k.download_info for k in o.k.kexts if k.download_info}


class IntelBluetoothPins(unittest.TestCase):
    def test_macos_26_newest_gets_the_2_5_3_pair(self):
        o, notes = ocpe("IntelBluetoothFirmware", "IntelBTPatcher", "BlueToolFixup", "Lilu"), []
        changed = bluetooth_pins.apply_kexts(o, "25.99.99", notes)
        self.assertEqual(sorted(changed), ["BlueToolFixup", "IntelBTPatcher", "IntelBluetoothFirmware"])
        got = info(o)
        self.assertEqual(got["IntelBluetoothFirmware"]["sha256"], "8ae1cad6edf39f524bf5a106b88a2ddfd27744c12612f631b451d4017ff8b70b")
        self.assertEqual(got["BlueToolFixup"]["sha256"], "842c82fac462e91d9564f9f4666555084549868bb5a9ca6af917ca563db0e4d0")
        self.assertEqual(got["IntelBluetoothFirmware"]["id"], 11716822)
        self.assertTrue(notes)

    def test_an_explicit_older_26_or_macos_15_keeps_the_engines_own_build(self):
        for mv in ("25.4.0", "25.0.0", "24.99.99"):
            o = ocpe("IntelBluetoothFirmware", "BlueToolFixup")
            self.assertEqual(bluetooth_pins.apply_kexts(o, mv, []), [], mv)
            self.assertEqual(info(o), {}, mv)

    def test_a_machine_without_intel_bluetooth_is_untouched_even_with_bluetoolfixup(self):
        o = ocpe("BlueToolFixup")
        self.assertEqual(bluetooth_pins.apply_kexts(o, "25.99.99", []), [])
        self.assertEqual(info(o), {})

    def test_unselected_kexts_are_not_given_a_download(self):
        o = ocpe("IntelBluetoothFirmware")
        self.assertEqual(bluetooth_pins.apply_kexts(o, "25.99.99", []), ["IntelBluetoothFirmware"])

    def test_every_pinned_url_is_licensed_and_the_size_and_hash_are_well_formed(self):
        for name, (url, size, sha) in bluetooth_pins.PINS.items():
            kind, project, _ = licenses.classify(url)
            key, entry = licenses.project(project or "")
            self.assertIsNotNone(entry, url)
            self.assertIn(entry["class"], licenses.ADMITTED, url)
            self.assertRegex(sha, r"^[0-9a-f]{64}$")
            self.assertGreater(size, 0)


if __name__ == "__main__":
    unittest.main()
