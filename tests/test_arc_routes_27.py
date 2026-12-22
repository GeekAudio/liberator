"""Intel Arc A-series (DG2) cards on macOS 27: with the kit's driver_arcxe package an Arc card stages on the apple path
(whose installer links the card's kernel drivers from the kit), the card's framebuffer argument goes only to such a
machine, and the sentence says whose driver it is. Without the package the card keeps the test path and says so.

Golden Gate's functions run in bash from the script's own text (tests/test_kepler_27.py's gg). Nothing outside a temporary
folder is read or written. ARCXE_PLIST names ArcXe.kext's Info.plist from a release: one arm then checks the id list
against the kext's own IOPCIPrimaryMatch."""
import json
import os
import pathlib
import plistlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from tests import test_kepler_27 as kp  # noqa: E402  (gg runs Golden Gate's functions from the script's text)

# ArcXe 0.30.0's ArcXe.kext IOPCIPrimaryMatch (25 ids, vendor 8086): what a DG2 card answers
ARC_IDS = sorted("%04X" % i for i in (0x5690, 0x5691, 0x5692, 0x56A0, 0x56A1, 0x56A2, 0x56BE, 0x56BF, 0x5693, 0x5694, 0x5695, 0x56A5,
                                       0x56A6, 0x56B0, 0x56B1, 0x56BA, 0x56BB, 0x56BC, 0x56BD, 0x5696, 0x5697, 0x56A3, 0x56A4, 0x56B2, 0x56B3))
HAS = 'KHAS="driver_arcxe.dir"'
KIT_JSON = ROOT / "kit/v3-kit.json"


def lg_funcs(*names):
    return "".join(kp.lg.gg_func(n) for n in names)


FUNCS = lambda *more: lg_funcs("intel_arc_id", "arc_here", *more)  # noqa: E731


def stage(displays, extra="", appleids="", more=()):
    out = kp.gg('stage_path; echo "GFX=$GFX"', env=f'GPUS=""; DISPLAYS="{displays}"; APPLEIDS="{appleids}"; {extra}\n' + FUNCS(*more))
    return out.strip().splitlines()[-1]


def caveat(gfx, displays, extra=""):
    return kp.gg(f'GFX={gfx}; LINKFALLBACK=0; graphics_path_caveat',
                 env=f'DISPLAYS="{displays}"; APPLEIDS=""\n{extra}\n' + FUNCS("amd_apple_native", "amd_plugin_kind", "rdna4_here", "graphics_path_caveat"))


class ArcRoutes(unittest.TestCase):
    def test_an_arc_card_stages_on_the_apple_path_when_the_kit_carries_the_package(self):
        for i in ARC_IDS:
            self.assertEqual(stage(f"8086:{i}", HAS), "GFX=apple", i)
        self.assertEqual(stage("8086:56A0 8086:9BC8", HAS), "GFX=apple")                  # beside the processor's graphics
        self.assertEqual(stage("8086:9BC8 8086:56A0", HAS), "GFX=apple")

    def test_control_without_the_package_the_card_keeps_the_test_path(self):
        self.assertEqual(stage("8086:56A0"), "GFX=test")
        self.assertIn("this kit carries no Arc package", caveat("test", "8086:56A0"))

    def test_negative_other_intel_graphics_and_nearby_ids_are_not_arc(self):
        for d in ("8086:3E92", "8086:9BC8", "8086:46A6", "8086:4905", "8086:56A7", "8086:5698", "8086:56B4", "8086:56B9", "8086:5689",
                  "10DE:56A0", "1002:56A0"):
            self.assertEqual(kp.gg(f'DISPLAYS="{d}"; arc_here && echo ARC || echo NOT', env=HAS + "\n" + FUNCS()).strip().splitlines()[-1],
                             "NOT", d)

    def test_the_ranges_are_the_kexts_ids(self):
        out = kp.gg('for i in $(seq 22016 22271); do d=$(printf "8086:%04X" "$i"); intel_arc_id "$d" && echo "$d"; done', env=FUNCS())
        self.assertEqual(sorted(x[5:] for x in out.split()), ARC_IDS)

    def test_the_ids_are_the_released_kexts_own_match_list(self):
        plist = os.environ.get("ARCXE_PLIST", "")
        if not plist or not os.path.isfile(plist):
            self.skipTest("ARCXE_PLIST not set")
        m = plistlib.load(open(plist, "rb"))["IOKitPersonalities"]["ArcXe"]["IOPCIPrimaryMatch"].split()
        # "0x56908086": device in the high half, vendor 8086 in the low half
        got = sorted("%04X" % (int(x, 16) >> 16) for x in m if int(x, 16) & 0xFFFF == 0x8086)
        self.assertEqual(got, ARC_IDS)

    def test_with_the_package_the_sentence_says_whose_driver_it_is_and_what_the_user_must_set(self):
        out = caveat("apple", "8086:56A0", HAS)
        self.assertIn("the ArcXe driver for Intel Arc A-series cards that this kit carries", out)
        self.assertIn("not written by NullMoth", out)
        self.assertIn("ResizeAppleGpuBars", out)

    def test_an_rx_9000_card_beside_an_arc_card_keeps_the_rx_9000_package(self):
        both = 'KHAS="driver_arcxe.dir driver_rdna4.dir"'
        self.assertIn("RDNA4 driver", caveat("apple", "1002:7550 8086:56A0", both))
        self.assertNotIn("ArcXe driver", caveat("apple", "1002:7550 8086:56A0", both))
        self.assertEqual(kp.gg('DISPLAYS="1002:7550 8086:56A0"; arc_here && ! rdna4_here && echo ARC-PKG || echo OTHER',
                               env=both + "\n" + FUNCS("amd_plugin_kind", "rdna4_here")).strip().splitlines()[-1], "OTHER")

    def test_the_cards_framebuffer_argument_goes_only_to_a_machine_that_gets_the_package(self):
        funcs = lg_funcs("not_for_this") + ('in_kit_list() { case "$1:$2" in only.arcxe:arcxefb=1) return 0;; esac; return 1; }\n'
                                           'intel_all_nometal() { return 1; }; rdna4_here() { return 1; }; EFIKIND=pc; HYBRID=0\n')

        def left_out(gfx, displays, extra=""):
            out = kp.gg(f'GFX={gfx}; not_for_this arcxefb=1 && echo LEFT-OUT || echo KEPT',
                        env=f'DISPLAYS="{displays}"\n{extra}\n' + FUNCS() + funcs)
            return out.strip().splitlines()[-1]
        self.assertEqual(left_out("apple", "8086:56A0", HAS), "KEPT")
        self.assertEqual(left_out("apple", "8086:9BC8", HAS), "LEFT-OUT")        # Intel's own graphics on Apple's driver
        self.assertEqual(left_out("nvidia", "8086:56A0", HAS), "LEFT-OUT")
        self.assertEqual(left_out("test", "8086:56A0"), "LEFT-OUT")

    def test_the_kit_manifest_names_the_package_the_argument_and_its_list(self):
        d = json.loads(KIT_JSON.read_text())
        self.assertEqual(d["driver_arcxe"], {"dir": "driver_arcxe", "installer": "install-arcxe.sh"})
        self.assertEqual(d["only"]["arcxe"], ["arcxefb=1"])
        self.assertIn("arcxefb=1", d["boot_args"])
        self.assertEqual(d["boot_args"].count("arcxefb=1"), 1)
        # nothing else of the manifest moved: the RX 9000 package and the nvidia list are as they were
        self.assertEqual(d["driver_rdna4"], {"dir": "driver_rdna4", "installer": "install-rdna4.sh"})
        self.assertEqual(d["only"]["nvidia"], ["NVRM.kext", "gfxrst=4", "nvrmholdcap=180"])


if __name__ == "__main__":
    unittest.main()
