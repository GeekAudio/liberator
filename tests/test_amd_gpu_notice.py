"""The engine's GPU pass emits a per-AMD-GPU build notice so the user sees, before building, what each AMD card gets.
Users brought RX 7900 XTX and RX 9070 cards and got only the generic "no supported GPU" path with no word on what to
expect; a native RX 6800 got no confirmation it was fully supported. The notice names the card and its macOS path."""
import unittest

from p1401 import amd_gpu, engine


class FakeChecker:
    def __init__(self, gpus):
        self.hardware_report = {"GPU": gpus, "Monitor": {}}

    def check_gpu_compatibility(self):
        pass  # the upstream check; a no-op here, so nothing exits

    def _widest_compatibility(self, comps):
        return None

    def _restrict_native_compatibility(self, widest):
        pass


class FakeHeadless:
    def __init__(self):
        self.policy, self.notices = engine.Policy(), []


def run(gpus):
    c, h = FakeChecker(gpus), FakeHeadless()
    engine._nullmoth_gpu_pass(c, h)
    c.check_gpu_compatibility()
    return h.notices


def amd(did, device_type="Discrete GPU"):
    return {"Manufacturer": "AMD", "Device ID": "1002-" + did, "Device Type": device_type}


class GpuPassNotice(unittest.TestCase):
    def test_rdna3_card_gets_its_notice(self):
        notes = run({"AMD Radeon RX 7900 XTX": amd("744C")})
        self.assertTrue(any(n.startswith("Graphics:") and "RX 7900 XTX" in n and "opt-in NullMoth test driver" in n
                            for n in notes), notes)

    def test_navi48_is_left_to_the_rdna4_driver_pass_not_announced_twice(self):
        # The GPU pass skips Navi 48 (amd_rdna4.NAVI48_IDS); the RDNA 4 kext pass emits the full notice instead.
        notes = run({"AMD Radeon RX 9070 XT": amd("7550")})
        self.assertFalse(any(n.startswith("Graphics:") for n in notes), notes)

    def test_navi44_is_left_to_the_rdna4_driver_pass_too(self):
        # Navi 44 (RX 9060) now gets the RDNA 4 kext experimentally (amd_rdna4.NAVI44_IDS): the GPU pass skips it as well.
        notes = run({"AMD Radeon RX 9060": amd("7590")})
        self.assertFalse(any(n.startswith("Graphics:") for n in notes), notes)

    def test_native_card_is_confirmed_supported(self):
        notes = run({"AMD Radeon RX 6800": amd("73BF")})
        self.assertTrue(any("RX 6800" in n and "full acceleration after" in n for n in notes), notes)

    def test_negative_control_an_nvidia_only_pc_gets_no_graphics_notice(self):
        notes = run({"NVIDIA GeForce RTX 4090": {"Manufacturer": "NVIDIA", "Device Type": "Discrete GPU",
                                                 "Device ID": "10DE-2684"}})
        self.assertFalse(any(n.startswith("Graphics:") for n in notes), notes)


if __name__ == "__main__":
    unittest.main()


class RaphaelGraniteRidgeRoute(unittest.TestCase):
    def test_the_two_rdna2_igpus_name_the_work_in_progress_not_a_dead_end(self):
        for dev in ("164E", "13C0"):
            notes = amd_gpu.notes({"GPU": {"AMD Radeon Graphics": {"Device ID": "1002-" + dev}}})
            self.assertEqual(len(notes), 1, dev)
            self.assertIn("bring-up kit", notes[0], dev)     # a route (NullMoth's RDNA 2 iGPU kit), not a dead end
            self.assertIn("basic display", notes[0], dev)
            self.assertNotIn("NootedRed kext supports", notes[0], dev)
            self.assertIn("2 graphics compute units", notes[0], dev)
        # another RDNA iGPU does not get the 2-CU sentence
        self.assertNotIn("compute units", amd_gpu.notes({"GPU": {"x": {"Device ID": "1002-1681"}}})[0])


class NootedRedIsLinkOnly(unittest.TestCase):
    """IGP-I4: a Ryzen Vega iGPU gets the author's page and nothing of NootedRed is fetched, bundled or selected."""
    def test_the_vega_note_links_the_author_and_says_we_do_not_download_it(self):
        n = amd_gpu.notes({"GPU": {"AMD Radeon Vega": {"Device ID": "1002-1636"}}})
        self.assertEqual(len(n), 1)
        self.assertIn("github.com/ChefKissInc/NootedRed", n[0])
        self.assertIn("bundling or downloading", n[0])

    def test_no_python_module_has_a_download_url_for_nootedred_or_nootrx(self):
        import glob, os, re
        root = os.path.join(os.path.dirname(__file__), "..", "p1401")
        bad = []
        for f in glob.glob(os.path.join(root, "*.py")):
            for i, line in enumerate(open(f, encoding="utf-8"), 1):
                if re.search(r"(NootedRed|NootRX|ChefKiss)[^\n]*/releases/download|releases/download/[^\n]*(NootedRed|NootRX)", line):
                    bad.append(f"{os.path.basename(f)}:{i}")
        self.assertEqual(bad, [])

    def test_the_engine_still_strips_both_from_every_build(self):
        from p1401 import policy
        self.assertIn("NootedRed.kext", policy.EXCLUDED_KEXTS)
        self.assertIn("NootRX.kext", policy.EXCLUDED_KEXTS)
