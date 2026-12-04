"""The AppleALC audio option's AppleHDA: own sealed volume first, then Apple's macOS 15 installer, else today's path (AF2).
No network and no volumes: the plan and the download are replaced by fixtures."""
import contextlib
import io
import os
import sys
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from p1401 import __main__ as cli  # noqa: E402
from p1401 import apple_fetch, apple_volume, engine  # noqa: E402

NONE_FOUND = {"applehda": "current-path", "log": "AppleHDA: no sealed volume holds it"}
OWN = {"applehda": "own-volume", "volume": "/Volumes/X", "version": "15.7", "build": "24G1", "kext": "/Volumes/X/AppleHDA.kext"}


def pol(**kw):
    base = dict(tahoe_audio="applealc", apple_audio_from_apple=True, apple_fetched="/Volumes/S/apple", apple_work="/Volumes/S/work")
    base.update(kw)
    return engine.Policy(**base)


class HdaSource(unittest.TestCase):
    def run_src(self, policy, plan=NONE_FOUND, fetch=None):
        notes = []
        env = {k: v for k, v in os.environ.items() if k not in ("NMX_APPLE_FETCHED", "NMX_APPLE_WORK")}
        with mock.patch.object(apple_volume, "plan", lambda *a, **k: plan), mock.patch.object(engine, "_hda_fetch_override", fetch), \
                mock.patch.dict(os.environ, env, clear=True):
            return engine._apple_hda_source(policy, notes), notes

    def test_an_item_for_macos_15_exists_and_the_default_major_for_it_is_15(self):
        self.assertEqual(apple_fetch.ITEMS["AppleHDA.kext"]["majors"], (15,))
        seen = {}

        def latest(major):
            seen["major"] = major
            raise apple_fetch.FetchStop("catalog", "stop here")
        apple_fetch.fetch_item("AppleHDA.kext", "/Volumes/S/w", "/tmp/unused-dest", latest=latest)
        self.assertEqual(seen["major"], 15)

    def test_own_sealed_volume_wins_and_nothing_is_downloaded(self):
        plan, notes = self.run_src(pol(), OWN, fetch=lambda *a: self.fail("downloaded"))
        self.assertEqual(plan["applehda"], "own-volume")
        self.assertTrue(any("own macOS 15.7" in n for n in notes), notes)

    def test_no_sealed_volume_takes_it_from_apples_installer(self):
        got = {"ok": True, "path": "/Volumes/S/apple/AppleHDA.kext", "sha256": "ab" * 32, "major": 15}
        plan, notes = self.run_src(pol(), fetch=lambda apple_dir, work: got)
        self.assertEqual((plan["applehda"], plan["path"], plan["major"]), ("apple-installer", got["path"], 15))
        self.assertTrue(any(n.startswith("OK AppleHDA.kext from Apple's macOS 15 installer") for n in notes), notes)

    def test_a_failed_fetch_keeps_todays_path_and_says_which_step_failed(self):
        bad = {"ok": False, "step": "signature", "why": "not signed by Apple", "fallback": "the current OCLP path", "tried": []}
        plan, notes = self.run_src(pol(), fetch=lambda *a: bad)
        self.assertEqual(plan["applehda"], "current-path")
        self.assertTrue(any("STOP AppleHDA.kext: step signature failed" in n for n in notes), notes)

    def test_no_folders_set_keeps_todays_path_and_names_the_two_flags(self):
        plan, notes = self.run_src(pol(apple_fetched="", apple_work=""), fetch=lambda *a: self.fail("downloaded"))
        self.assertEqual(plan["applehda"], "current-path")
        self.assertTrue(any("--apple-fetched, --apple-work" in n for n in notes), notes)

    def test_flag_off_or_another_audio_choice_changes_nothing(self):
        for p in (pol(apple_audio_from_apple=False), pol(tahoe_audio="nmxaudio")):
            plan, notes = self.run_src(p, fetch=lambda *a: self.fail("downloaded"))
            self.assertIsNone(plan)
            self.assertEqual(notes, [])


class Flag(unittest.TestCase):
    def policy_for(self, *extra):
        seen = {}

        def fake_build(report, acpi, out, pol, echo=False, download=True):
            seen["pol"] = pol
            return mock.Mock(ok=True, macos_version="26", smbios="x", needs_oclp=False, error="", decisions=[])
        with mock.patch.object(engine, "build", fake_build), contextlib.redirect_stdout(io.StringIO()):
            cli.main(["build", "r.json", "acpi", "/tmp/out-unused", *extra])
        return seen["pol"]

    def test_the_flag_reaches_the_policy_and_is_off_by_default(self):
        self.assertTrue(self.policy_for("--apple-audio-from-apple").apple_audio_from_apple)
        self.assertFalse(self.policy_for().apple_audio_from_apple)


if __name__ == "__main__":
    unittest.main()
