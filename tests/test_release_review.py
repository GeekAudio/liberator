"""Arms for faults found by reading the code before a release. Each names the failure it keeps out."""
import importlib.util
import os
import re
import unittest

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def text(*rel):
    with open(os.path.join(HERE, *rel)) as fh:
        return fh.read()


class LayDown(unittest.TestCase):
    def test_the_record_of_this_runs_volumes_keeps_its_name_to_the_end(self):
        """A stop reads REC to take away the volumes this run made. When the DriverKit recipe took the same name, a
        late stop removed no volume and deleted the kit's recipe instead."""
        s = text("kit", "laydown", "lay-down-27.sh")
        assigned = re.findall(r'(?m)^\s*REC=(\S*)', s)
        self.assertEqual(assigned, ['"";', '$WORK/volumes.created;'], assigned)
        self.assertIn('DKREC=$HERE/../system/driverkit/dsc-recipe.json', s)
        self.assertNotIn('raw -o - "$REC"', s)


class SystemUninstall(unittest.TestCase):
    def setUp(self):
        s = text("kit", "system", "install-system.sh")
        a = s.index('if [ "$MODE" = "--uninstall" ]; then')
        self.block = s[a:s.index('echo "== 1. the kit is intact"')]

    def test_nothing_is_removed_before_every_put_back_is_known_to_have_worked(self):
        """The gates are named by Apple's own job files, which the uninstall puts back. Removing the gates after a
        put-back failed leaves a Mac with no desktop."""
        b = self.block
        writable, counted, first_rm = b.index("/sbin/mount -uw"), b.index('[ "$nfail" = 0 ] || die'), b.index("rm -rf")
        self.assertLess(writable, b.index('cp -p "$b"'))
        self.assertLess(counted, first_rm)
        self.assertLess(counted, b.index("launchctl bootout"))

    def test_every_job_the_install_places_is_taken_away(self):
        self.assertIn("com.nullmoth.a2xuserapps.plist", self.block)


class ApplePathCopy(unittest.TestCase):
    def test_a_copy_that_failed_is_not_moved_into_place(self):
        s = text("kit", "driver_apple", "install-apple.sh")
        put = s[s.index("put() {"):s.index('grep -qxF "$(rel "$2")" "$ADDED" || rel "$2" >> "$ADDED"; }')]
        self.assertEqual(len(re.findall(r'cp -R?X "\$1" "\$2\.gg-new" \|\| \{ rm -r?f "\$2\.gg-new"; die ', put)), 2, put)


class Rdna4Swap(unittest.TestCase):
    def test_the_metal_driver_and_the_service_change_places_by_rename(self):
        s = text("kit", "driver_rdna4", "install-rdna4.sh")
        place = s[s.index('echo "STEP placing the Metal driver and its services"'):]
        self.assertNotIn('rm -rf "$GB/Navi48Metal.bundle" ', place)
        self.assertNotIn('rm -rf "$N" && mv', s)
        self.assertIn('mv "$GB/Navi48Metal.bundle" "$GB/Navi48Metal.bundle.old"', s)


class KeplerRange(unittest.TestCase):
    def test_the_app_offers_the_kepler_kit_for_the_cards_setup_accepts(self):
        self.assertIn("r(0x1280, 0x12BF)", text("mac", "Sources", "App+Scan.swift"))
        self.assertIn("16#12bf", text("mac", "Resources", "nullmoth-golden-gate.sh"))


class KitInstallNeedsNoPackage(unittest.TestCase):
    def test_a_kit_install_on_macos_27_is_decided_before_the_driver_package_is_looked_for(self):
        s = text("mac", "Sources", "main.swift")
        case = s[s.index('case "run":'):s.index('case "restart":')]
        self.assertLess(case.index("kitRun"), case.index("rootPackage()"))
        self.assertIn('if mode == "remove" || kitRun { run(mode: mode, pkg: ""', case)


class DownloadsGate(unittest.TestCase):
    def test_a_tree_with_nothing_to_check_fails_the_gate(self):
        spec = importlib.util.spec_from_file_location("check_downloads", os.path.join(HERE, "tools", "check", "check_downloads.py"))
        m = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(m)
        self.assertEqual(m.main([os.path.join(HERE, "no-such-tree-for-this-test")]), 1)


class Pack(unittest.TestCase):
    def test_the_archive_is_not_made_through_a_pipe_whose_first_half_is_unchecked(self):
        s = text("mac", "tools", "pack_v3_kit.sh")
        self.assertNotIn("| gzip", s)
        self.assertIn('gzip -n -9 < "$W/kit.tar" > "$OUT/$NAME" ||', s)


class SecondReview(unittest.TestCase):
    def test_a_start_that_did_not_arm_turns_the_display_preference_off(self):
        """The preference outlives a start. Left on by a good start, it sent the window server down the armed path on
        a later start where the arm did not take."""
        s = text("kit", "system", "bringup", "ws-gate.sh")
        for line in ('debug.nvaccelfb does not answer - not arming', 'level 1 did not take - starting WindowServer on the software compositor'):
            at = s.index(line)
            before = s[s.rindex("\n", 0, s.rindex("\n", 0, at)):at]
            self.assertIn("coredisplay_off", before, line)
            self.assertEqual(s[at:].split("\n")[1].strip(), "return", line)

    def test_uninstall_puts_routed_programs_back_before_their_tools_go(self):
        s = text("kit", "system", "install-system.sh")
        b = s[s.index('if [ "$MODE" = "--uninstall" ]; then'):s.index('echo "== 1. the kit is intact"')]
        undo = b.index('"$UA" --undo')
        self.assertLess(b.index('[ "$nfail" = 0 ] || die'), undo)
        self.assertLess(undo, b.index("launchctl bootout"))
        self.assertLess(undo, b.index("rm -rf"))

    def test_driver_uninstall_unlocks_a_file_and_keeps_a_loader_another_package_uses(self):
        s = text("kit", "driver", "install-driver.sh")
        b = s[s.index('if [ "$MODE" = "--uninstall" ]; then\n  [ -d "$STATE" ]'):s.index('echo "== 0. which kernel collection')]
        u = b[b.index("undo() {"):b.index("walk undo")]
        self.assertLess(u.index("chflags noschg,nouchg"), u.index("rm -f"))
        self.assertLess(u.index("chflags noschg,nouchg"), u.index("cp -pP"))
        self.assertLess(b.index('kc_installed_kexts "$DATA" driver'), b.index('rm -f "$(r "$AUX_JOB_PATH")"'))

    def test_every_ruled_out_patch_of_the_public_list_has_its_mark(self):
        """A row with no mark is left out of the kit, and setup then meets that patch as one it has never seen. The one
        row without a mark is the same entry as a marked row under another comment."""
        import json
        left = json.loads(text("tools", "build", "patches_27.json"))["left"]
        bare = [r["comment"] for r in left if not r.get("mark")]
        self.assertEqual(bare, ["CaseySJ | probeBusGated | Disable 10 bit tags | 12.0+"], bare)
        self.assertIn("8fc72294d3c15b367c8e453002953f31229ef948be9c7d6c6ca57ee235e61dab", [r.get("mark") for r in left])

    def test_a_timed_out_step_says_it_may_still_be_running(self):
        self.assertIn("may still be running in the background", text("mac", "Sources", "Privileged.swift"))


class UpdateOverAnInstall(unittest.TestCase):
    OLD = '  rel=${dst#"$SYS"}; rel=${rel#"$DATA"}; mkdir -p'
    NOW = '  case "$dst" in "$DATA"/*) rel=${dst#"$DATA"};; *) rel=${dst#"$SYS"};; esac; mkdir -p'

    def keep(self, fn):
        import subprocess, tempfile
        with tempfile.TemporaryDirectory() as t:
            sysv, data = os.path.join(t, "macOS 27"), os.path.join(t, "macOS 27 - Data")
            for root, rel in ((data, "Library/NullMoth/bringup/ws-gate.sh"), (sysv, "usr/libexec/a2x/tool")):
                os.makedirs(os.path.dirname(os.path.join(root, rel)))
                with open(os.path.join(root, rel), "w") as fh:
                    fh.write("old\n")
            new = os.path.join(t, "new")
            with open(new, "w") as fh:
                fh.write("new\n")
            script = ('SYS="$1"; DATA="$2"; RUNBK="$DATA/Library/NullMoth/backups/system-run"; RUNBK_USED=0\n' + fn +
                      '\nbackup_current "$DATA/Library/NullMoth/bringup/ws-gate.sh" "$3" || exit 11\n'
                      'backup_current "$SYS/usr/libexec/a2x/tool" "$3" || exit 12\n')
            r = subprocess.run(["/bin/bash", "-c", script, "x", sysv, data, new], capture_output=True, text=True)
            bk = os.path.join(data, "Library/NullMoth/backups")
            kept = os.path.isfile(os.path.join(bk, "system-run/Library/NullMoth/bringup/ws-gate.sh")) \
                and os.path.isfile(os.path.join(bk, "system-run/usr/libexec/a2x/tool"))
            return r.returncode, kept, sorted(os.listdir(bk)) if os.path.isdir(bk) else []

    def test_a_replaced_file_on_the_data_volume_is_kept_under_the_dated_folder(self):
        """Found on a real Mac: the data volume of a system that is not running is "<system volume> - Data". The copy of
        a replaced start-up script went to a folder beside the dated one and the install stopped, so no update over an
        existing macOS 27 could replace a changed script. The function itself is run, on volumes named that way; the
        control is the same function as it was written before, which must stop."""
        s = text("kit", "system", "install-system.sh")
        a = s.index("backup_current() {"); fn = s[a:s.index("# MEASURED on macOS 27.2", a)]
        self.assertEqual(fn.count(self.NOW), 1)
        self.assertEqual(self.keep(fn), (0, True, ["system-run"]))
        rc, kept, _ = self.keep(fn.replace(self.NOW, self.OLD))
        self.assertEqual((rc, kept), (11, False))


class DisplaySettingsUnderOpenCore(unittest.TestCase):
    """A config that lists boot-args under NVRAM.Delete has OpenCore put its own line back at every start. The settings
    panel wrote display settings to NVRAM alone, so each one was gone after the restart it asked for."""
    GUID = "7C436110-AB2A-4BBB-A880-FE41995C9F82"

    def run_block(self, arg, line="-v keepsyms=1 nvfbhdr=0"):
        import plistlib, subprocess, tempfile
        s = text("mac", "Resources", "nullmoth-setup.sh")
        a = s.index('if [ -n "${DISPARG:-}" ]; then'); block = s[a:s.index("\nfi\n", a) + 4]
        with tempfile.TemporaryDirectory() as t:
            cfg = os.path.join(t, "config.plist")
            with open(cfg, "wb") as fh:
                plistlib.dump({"NVRAM": {"Add": {self.GUID: {"boot-args": line}}}}, fh)
            stubs = ('C="$1"; DISPARG="$2"; B=%s; NV="$3"\n'
                     'has() { plutil -extract "$1" raw -o - "$C" >/dev/null 2>&1; }\n'
                     'get() { plutil -extract "$1" raw -o - "$C" 2>/dev/null; }\n'
                     'step() { :; }; ok() { :; }; note() { :; }; cleanup() { :; }; ro_why() { :; }\n'
                     'stop() { echo "STOP $*"; exit 7; }\n'
                     'nvram() { printf "boot-args\\t-v nvfbhdr=0\\n"; }\n'
                     'nvram_boot_args() { printf "%%s" "$1" > "$NV"; }\n') % self.GUID
            nv = os.path.join(t, "nvram.txt")
            r = subprocess.run(["/bin/bash", "-c", stubs + block, "x", cfg, arg, nv], capture_output=True, text=True)
            with open(cfg, "rb") as fh:
                now = plistlib.load(fh)["NVRAM"]["Add"][self.GUID]["boot-args"]
            wrote = None
            if os.path.exists(nv):
                with open(nv) as fh:
                    wrote = fh.read()
            backups = [f for f in os.listdir(t) if f.startswith("config.plist.nullmoth-display-")]
            return r.returncode, r.stdout, now, wrote, len(backups)

    def test_a_setting_goes_into_the_configs_line_and_into_nvram(self):
        rc, out, now, wrote, backups = self.run_block("nvfbhdr=1")
        self.assertEqual((rc, now, wrote, backups), (0, "-v keepsyms=1 nvfbhdr=1", "-v nvfbhdr=1", 1), out)
        self.assertIn("RESULT ok", out)

    def test_an_empty_value_takes_the_setting_out_of_both(self):
        rc, out, now, wrote, _ = self.run_block("nvfbhdr=")
        self.assertEqual((rc, now, wrote), (0, "-v keepsyms=1", "-v"), out)

    def test_a_name_that_is_not_the_drivers_or_a_value_with_a_space_changes_nothing(self):
        for arg in ("keepsyms=0", "nvfbhdr=1 -x", "nvfbhdr"):
            rc, out, now, wrote, backups = self.run_block(arg)
            self.assertEqual((rc, now, wrote, backups), (7, "-v keepsyms=1 nvfbhdr=0", None, 0), arg + out)

    def test_the_panel_takes_that_road_on_a_mac_started_by_opencore(self):
        s = text("mac", "Sources", "SettingsPanel.swift")
        self.assertIn('if case .bootArgs = change, startedByOpenCore()', s)
        self.assertIn('["--display-arg", "\\(s.key)=\\(v ?? "")"]', s)
        self.assertIn('opencore-version', s)


class WhatAGreenRunLeavesOut(unittest.TestCase):
    def test_the_test_command_names_every_skipped_arm_and_runs_the_engines_own_test(self):
        s = text("tools", "test-all.sh")
        self.assertIn("sed 's/^ */SKIPPED /'", s)
        self.assertIn('p1401/test_*.py; do', s)

    def test_the_gate_control_stands_on_the_file_under_test(self):
        """It read a commit that is in neither repository, so it answered UNKNOWN on every run and nothing ran it."""
        s = text("p1401", "test_experimental_opt_in.py")
        self.assertNotIn('"git"', s)
        self.assertIn("text.count(gate) != 1", s)

    def test_pack_names_a_bundle_whose_program_has_no_signature(self):
        """The check stepped over any bundle that was not signed, so a plugin with its seal taken off was packed unseen.
        The statement itself is run on a bundle of data, which passes, and on one holding a program, which is named."""
        import shutil, subprocess, tempfile
        s = text("mac", "tools", "pack_v3_kit.sh")
        a = s.index("sigbad=$("); stmt = s[a:s.index("\n", s.index("done)", a)) + 1]
        with tempfile.TemporaryDirectory() as kit:
            os.makedirs(os.path.join(kit, "a", "Data.bundle", "Contents"))
            with open(os.path.join(kit, "a", "Data.bundle", "Contents", "Info.plist"), "w") as fh:
                fh.write("<plist/>\n")
            exe = os.path.join(kit, "b", "Prog.bundle", "Contents", "MacOS")
            os.makedirs(exe)
            shutil.copy("/usr/bin/true", os.path.join(exe, "Prog"))
            subprocess.run(["codesign", "--remove-signature", os.path.join(exe, "Prog")], capture_output=True)
            r = subprocess.run(["/bin/bash", "-c", 'KIT="$1"\n' + stmt + 'printf "%s\\n" "$sigbad"', "x", kit],
                               capture_output=True, text=True)
            self.assertEqual(r.stdout.strip(), "b/Prog.bundle: holds a program and is not signed", r.stdout + r.stderr)


class WifiKeptKey(unittest.TestCase):
    """The Wi-Fi extension kept the last key the system handed down and put it into any later join whose request
    carried none: a join to another network, or to an open one, went out with the first network's key."""

    def test_the_kept_key_goes_to_its_own_network_only(self):
        import shutil, subprocess, tempfile
        if not shutil.which("cc"):
            self.skipTest("no C compiler here: the kept-key test program was not built")
        src = os.path.join(HERE, "source", "wifi", "Tests", "kept_key_selftest.c")
        inc = os.path.join(HERE, "source", "wifi", "Kexts", "RTW89Wifi")
        with tempfile.TemporaryDirectory() as t:
            exe = os.path.join(t, "kept")
            b = subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-I", inc, "-o", exe, src], capture_output=True, text=True)
            self.assertEqual(b.returncode, 0, b.stderr)
            r = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout)
            self.assertIn("ok    another network never gets it", r.stdout)
            self.assertIn("0 failed", r.stdout)

    def test_a_join_takes_the_kept_key_through_that_one_function(self):
        s = text("source", "wifi", "Kexts", "RTW89Wifi", "RTW89Wifi.cpp")
        a = s.index("IOReturn RTW89Wifi::requestJoin("); b = s[a:s.index("IOReturn RTW89Wifi::currentBss(", a)]
        self.assertEqual(b.count("fStoredKey"), 1, "the kept key is read in one place")
        self.assertLess(b.index("rtww_kept_key_for(&fKept"), b.index("key = fStoredKey"))
        self.assertIn("requestLeave(); forgetKey();", s)     # Wi-Fi off forgets it


if __name__ == "__main__":
    unittest.main()
