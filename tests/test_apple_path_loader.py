"""Apple's own graphics drivers need a loader for the collection they are linked into.

macOS 27 loads an auxiliary kernel collection through kernelmanagerd, which does not run translated (field reports:
"kernelmanagerd is not activate", "kernelmanagerd blocked by a2x (no AMD/audio)"). The NVIDIA and test packages
therefore place the kit's own loader and its launch job. The Apple package placed the collection and nothing to load
it, so every machine on Apple's drivers - AMD cards, Intel graphics, a real Mac's own - started with none of them.

The arms read the three installers and compare what each one places.
"""
import os
import re
import subprocess
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def installer(name):
    with open(os.path.join(ROOT, "kit", name), encoding="utf-8") as fh:
        return fh.read()


class LoaderOnEveryPath(unittest.TestCase):
    def setUp(self):
        self.apple = installer("driver_apple/install-apple.sh")
        self.igpu = installer("driver_test/install-igpu.sh")
        self.nvidia = installer("driver/install-driver.sh")

    def test_every_package_that_places_a_collection_places_its_loader(self):
        for name, text in (("apple", self.apple), ("test", self.igpu), ("nvidia", self.nvidia)):
            self.assertIn("auxkcload-job.sh", text, f"the {name} package does not even read the loader's helpers")
        for name, text in (("apple", self.apple), ("test", self.igpu)):
            self.assertIn('aux_place "$SYS" "$DATA" "$LOADER"', text, f"the {name} package does not place the loader")
            self.assertIn("aux_retire_old", text, f"the {name} package leaves an older loader behind")

    def test_no_package_signs_the_loader_itself(self):
        """aux_place re-signs with --preserve-metadata=entitlements and then refuses if the
        kext-collection-management entitlement is gone. The kernel rejects a loadfilesetkc request from a client
        without it and the collection stays unloaded for the whole boot, so a package that signs the loader its own
        way places a loader that cannot load."""
        for name, text in (("apple", self.apple), ("test", self.igpu)):
            self.assertNotIn('codesign --force --sign - --identifier "$(aux_label)"', text, name)
        helpers = installer("driver/auxkcload-job.sh")
        self.assertIn("--preserve-metadata=entitlements", helpers)
        self.assertIn("grep -q kext-collection-management", helpers)

    def test_the_apple_package_refuses_before_it_places_anything(self):
        """The refusal used to sit after the collection and the drivers were already written, so it said "nothing was
        changed" about a machine that had been changed."""
        check = self.apple.index('if [ -n "$LOADER" ] && [ -f "$LOADER" ]; then')
        first_put = self.apple.index('put "$WORK/aux.kc"')
        dry_exit = self.apple.index('dry run finished; nothing was changed')
        self.assertLess(check, first_put, "the check runs after files are placed")
        self.assertLess(check, dry_exit, "a dry run exits before the check, so it never reports the problem")
        self.assertIn("Nothing was changed", self.apple[check:check + 400])

    def test_a_dry_run_does_not_need_the_nvidia_package_beside_it(self):
        # the fixtures of test_install_apple_models have no sibling driver package, and neither does a hand-made one
        self.assertIn('[ -f "$AUXJOB" ] && { . "$AUXJOB" && AUX_HELPERS=1; }', self.apple)
        self.assertNotIn('. "$PAYLOAD/../driver/auxkcload-job.sh" || die', self.apple)

    def test_the_apple_package_records_the_skip_list_for_its_own_undo(self):
        # it has no rec(); its record is the added list, and --uninstall reads that
        self.assertIn('rel "$SKIP" >> "$ADDED"', self.apple)
        self.assertNotIn('rec "$SKIP"', self.apple)

    def test_the_apple_package_names_its_graphics_path_like_the_test_one_does(self):
        # the start report answers "unknown" without this file, so an Apple-path machine could not be told apart
        self.assertIn("bringup/graphics-path", self.apple)
        self.assertIn("printf 'apple\\n'", self.apple)

    def test_the_loader_is_looked_up_where_kits_actually_carry_it(self):
        """Both packages looked only at driver/payload/usr/libexec/auxkcload, and no kit since Beta 8 carries it there
        (kit-b8-final's own MANIFEST lists it at /Library/NullMoth/bringup/auxkcload). That made the test path
        uninstallable through the app - the refusal appears eight times in the field between 12-09 and 12-14 - and
        would have refused every Apple-path install. The kit's own path first, the old one as the fallback."""
        for name, text in (("apple", self.apple), ("test", self.igpu)):
            self.assertIn('"$PAYLOAD/../driver/payload$(aux_bin_path)"', text, name)
            self.assertIn('"$PAYLOAD/../driver/payload$(aux_old_bin_path)"', text, name)
            self.assertNotIn('/driver/payload/usr/libexec/auxkcload', text, name)

    def test_a_dry_run_reports_a_missing_loader_and_an_install_stops(self):
        m = re.search(r'if \[ -n "\$LOADER" \] && \[ -f "\$LOADER" \]; then(.+?)\nfi\n', self.apple, re.S)
        self.assertTrue(m, "the loader check is not there")
        self.assertIn('elif [ "$MODE" = --apply ]; then', m.group(1))
        self.assertIn("die ", m.group(1))
        self.assertIn("an install would stop here", m.group(1))


class MissingDriverCode(unittest.TestCase):
    """A Debug Kit without a monitor-control driver must not stop the whole install.

    KDK 26.7.4 (25G429) holds no AppleMCCSControl.kext, and the installer treated every name that looks like graphics
    as a reason to stop, so a Ryzen laptop could not finish at all. MCCS and the display object carry brightness and
    DDC for an external screen, not the picture."""

    def setUp(self):
        self.apple = installer("driver_apple/install-apple.sh")

    def essential(self, bundle_id):
        line_gfx = next(l for l in self.apple.splitlines() if l.startswith("is_gfx() {"))
        line_ess = next(l for l in self.apple.splitlines() if l.startswith("gfx_essential() {"))
        prog = f"set -u\n{line_gfx}\n{line_ess}\nif gfx_essential {bundle_id!r}; then echo yes; else echo no; fi"
        return subprocess.run(["/bin/bash", "-c", prog], capture_output=True, text=True, timeout=30).stdout.strip()

    def test_a_driver_that_draws_is_still_a_reason_to_stop(self):
        for i in ("com.apple.AMDRadeonX6000", "com.apple.driver.AppleIntelKBLGraphicsFramebuffer",
                  "com.apple.GeForce", "com.apple.driver.AppleGPUWrangler"):
            self.assertEqual(self.essential(i), "yes", i)

    def test_monitor_control_and_the_display_object_are_not(self):
        for i in ("com.apple.driver.AppleMCCSControl", "com.apple.driver.AppleDisplay"):
            self.assertEqual(self.essential(i), "no", i)

    def test_a_driver_that_is_not_graphics_at_all_is_not_essential(self):
        self.assertEqual(self.essential("com.apple.driver.AppleHDA"), "no")

    def test_the_stop_is_decided_by_the_narrow_test(self):
        self.assertIn('nocode_drop() { gfx_essential "$id" && die', self.apple)


if __name__ == "__main__":
    unittest.main()
