using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Web.Script.Serialization;
using System.Windows.Forms;

namespace A1401
{
    partial class MainForm
    {
        // "Update driver": the newest driver release and 1401 Mac app, verified against the release's SHA256SUMS.txt, into
        // this app's NullMoth folder (what the next stick gets) and onto any plugged-in 1401 stick (what the Mac installs).
        async void UpdateDriver()
        {
            if (busy) return;
            busy = true; drvLink.Enabled = false;
            var dirs = new List<string> { Engine.NullMothDir };
            foreach (var drv in System.IO.DriveInfo.GetDrives())
            {
                try { if (drv.IsReady && drv.DriveType == System.IO.DriveType.Removable && Directory.Exists(Path.Combine(drv.RootDirectory.FullName, "NullMoth"))) dirs.Add(Path.Combine(drv.RootDirectory.FullName, "NullMoth")); }
                catch (Exception) { }   // best effort: a removable drive that cannot be read is skipped
            }
            var lines = new List<string>();
            int rc = await Engine.Run("p1401.nullmoth update " + string.Join(" ", dirs.Select(Engine.Q)), l => { lock (lines) lines.Add(l); });
            ReportSaveStatus();
            busy = false; drvLink.Enabled = true;
            var text = string.Join("\r\n", lines.Where(l => !l.StartsWith("PROGRESS ")));
            MessageBox.Show(this, rc == 0 ? Loc.T("The NVIDIA driver is up to date.\r\n\r\n") + text + (dirs.Count > 1 ? "" : Loc.T("\r\n\r\nNo 1401 stick was plugged in; plug it in and run this again to update it too."))
                                          : Loc.T("The driver could not be updated:\r\n\r\n") + text, Loc.T("1401 - Update driver"));
        }

        // "Update 1401": the engine downloads the newest Windows app from the 1401 release, checks it against the release's
        // SHA256SUMS.txt and unpacks it; a small script then waits for this window to close, keeps a copy of the current
        // folder, mirrors the new files in (puts the copy back if that fails), and opens 1401 again. No reinstall.
        // Prepare for Golden Gate: stages the macOS 27 startup files on the plugged-in 1401 stick, beside the ones it
        // starts from now (p1401/golden_gate.py). The stick keeps starting macOS 26 until the switch is confirmed in the
        // Mac app or with "p1401 golden-gate activate". Without a v3 kit the button is never shown and this returns.
        async void PrepareGoldenGate()
        {
            if (busy || V3Kit() == "") return;
            string root = null;
            foreach (var drv in System.IO.DriveInfo.GetDrives())
            {
                try { if (drv.IsReady && drv.DriveType == System.IO.DriveType.Removable && File.Exists(Path.Combine(drv.RootDirectory.FullName, "EFI", "OC", "config.plist"))) { root = Path.Combine(drv.RootDirectory.FullName, "."); break; } }
                catch (Exception) { }   // best effort: a removable drive that cannot be read is skipped
            }
            if (root == null) { MessageBox.Show(this, Loc.T("Plug in the 1401 USB stick this PC starts macOS 26 from, then press the button again."), Loc.T("1401 - Golden Gate")); return; }
            var rep = scanDir == null ? null : Path.Combine(scanDir, "Report.json");
            if (rep == null || !File.Exists(rep)) { MessageBox.Show(this, Loc.T("Check this PC first, so 1401 knows its graphics card."), Loc.T("1401 - Golden Gate")); return; }
            busy = true; goldenGate.Enabled = false;
            var lines = new List<string>();
            int rc = await Engine.Run("p1401 golden-gate stage " + Engine.Q(root) + " --plain --v3-kit " + Engine.Q(V3Kit()) + " --report " + Engine.Q(rep), l => { lock (lines) lines.Add(l); });
            busy = false; goldenGate.Enabled = true;
            MessageBox.Show(this, (rc == 0 ? Loc.T("The macOS 27 startup files are staged on the stick. It still starts macOS 26.\r\n\r\n")
                                           : Loc.T("Golden Gate could not be prepared. Nothing on the stick was changed.\r\n\r\n")) + string.Join("\r\n", lines), Loc.T("1401 - Golden Gate"));
        }

        async void UpdateApp()
        {
            if (busy) return;
            busy = true; appLink.Enabled = false;
            string have = Application.ProductVersion.Split('+')[0];
            string work = Path.Combine(Engine.Work, "app-update");
            var lines = new List<string>();
            int rc = await Engine.Run("p1401.nullmoth appupdate " + Engine.Q(have) + " " + Engine.Q(work), l => { lock (lines) lines.Add(l); });
            busy = false; appLink.Enabled = true;
            string result = lines.LastOrDefault(l => l.StartsWith("RESULT ")) ?? "RESULT stop: the update check did not answer";
            if (result.StartsWith("RESULT uptodate"))
            { MessageBox.Show(this, "1401 " + have + " is the newest version.", "1401 - Update"); return; }
            if (rc != 0 || !result.StartsWith("RESULT ready "))
            { MessageBox.Show(this, "1401 could not update itself:\r\n\r\n" + result.Substring(7), "1401 - Update"); return; }
            var parts = result.Split(new[] { ' ' }, 4);
            string version = parts[2], src = parts[3], home = Engine.Home.TrimEnd('\\');
            if (!File.Exists(Path.Combine(src, "1401.exe"))) { MessageBox.Show(this, "The downloaded 1401 has no 1401.exe; nothing was changed.", "1401 - Update"); return; }
            if (MessageBox.Show(this, "1401 " + version + " is downloaded and checked. 1401 closes, updates itself and opens again.", "1401 - Update",
                                MessageBoxButtons.OKCancel) != DialogResult.OK) return;
            string backup = Path.Combine(work, "previous"), script = Path.Combine(work, "swap.cmd");
            // Only 1401's own files move: its top-level files are copied and its engine and NullMoth folders mirrored. A /MIR of
            // the whole folder would delete everything else in it when someone runs 1401 from Downloads or the Desktop.
            File.WriteAllText(script, string.Join("\r\n", new[] {
                "@echo off",
                ":wait",
                "tasklist /FI \"PID eq %1\" 2>nul | find \"%1\" >nul && (timeout /t 1 /nobreak >nul & goto wait)",
                "call :put \"%~3\" \"%~4\" || goto start",
                "call :put \"%~2\" \"%~3\" || call :put \"%~4\" \"%~3\"",
                ":start",
                "start \"\" \"%~3\\1401.exe\"",
                "exit /b 0",
                ":put",
                "robocopy \"%~1\" \"%~2\" 1401.exe 1401.exe.config README.txt LICENSE.txt BUILD-MANIFEST.json /R:2 /W:1 >nul",
                "if %ERRORLEVEL% GEQ 8 exit /b 1",
                "robocopy \"%~1\\engine\" \"%~2\\engine\" /MIR /R:2 /W:1 >nul",
                "if %ERRORLEVEL% GEQ 8 exit /b 1",
                "if exist \"%~1\\NullMoth\" robocopy \"%~1\\NullMoth\" \"%~2\\NullMoth\" /MIR /R:2 /W:1 >nul",
                "if %ERRORLEVEL% GEQ 8 exit /b 1",
                "exit /b 0",
                "" }));
            Process.Start(new ProcessStartInfo("cmd.exe", "/c \"\"" + script + "\" " + Process.GetCurrentProcess().Id + " \"" + src + "\" \"" + home + "\" \"" + backup + "\"\"")
            { CreateNoWindow = true, UseShellExecute = false, WorkingDirectory = work });
            Close();
        }

        void Say(string s)
        {
            if (InvokeRequired) { BeginInvoke(new Action<string>(Say), s); return; }
            if (s.StartsWith("PROGRESS ")) { int p; var parts = s.Split(' '); if (int.TryParse(parts[1], out p)) bar.Value = Math.Max(0, Math.Min(100, p)); return; }
            log.AppendText(s + Environment.NewLine);
        }

        // Saves the built EFI folder as a zip instead of writing a stick (p1401.efi_export). UNVERIFIED: no .NET SDK here.
        async void SaveEfiZip()
        {
            if (string.IsNullOrEmpty(efiDir) || !File.Exists(Path.Combine(efiDir, "EFI", "OC", "config.plist")))
            {
                MessageBox.Show(Loc.T("The EFI has not been built yet."), "1401");
                return;
            }
            using (var dlg = new SaveFileDialog { Filter = "Zip (*.zip)|*.zip", FileName = "1401-EFI.zip" })
            {
                if (dlg.ShowDialog(this) != DialogResult.OK) return;
                string result = "";
                int rc = await Engine.Run("p1401.efi_export " + Engine.Q(efiDir) + " " + Engine.Q(dlg.FileName), line => { if (line.StartsWith("EXPORT ")) result = line.Substring(7); });
                MessageBox.Show(rc == 0 ? Loc.T("Saved the EFI folder as a zip.") : Loc.T("The zip was not saved.") + "\r\n" + result, "1401");
            }
        }

        void Show(params Control[] on)
        {
            foreach (Control c in new Control[] { facts, bar, log, disks, refresh, saveZip, osPick, expDrivers, persistNvram, externalTarget, newIdentity, utbPick, recoveryPick, storPrepare, storFinish, storUndo, guide, ocLink, logLink, armApps, fullInstaller, goldenGate }) c.Visible = on.Contains(c);
            drvLink.Visible = logLink.Visible;
            appLink.Visible = logLink.Visible;
            coffeeLink.Visible = logLink.Visible;
            creditsLink.Visible = logLink.Visible;
            doctorLink.Visible = logLink.Visible;
            firmwareLink.Visible = (page == 1 || page == 2) && firmwareGuideFile != null && File.Exists(firmwareGuideFile);
            firmwareLink.Enabled = !busy;
        }

        void Go(int p)
        {
            if (busy || p < 0 || p >= Steps.Length) return;
            page = p;
            body.AutoScrollPosition = Point.Empty;
            headTitle.Text = "1401 — " + Loc.T(Steps[p]);
            nav.Invalidate();
            for (int i = 0; i < Steps.Length; i++)
            {
                side[i].ForeColor = i == page ? Theme.Purple : (i < page ? Theme.Cyan : Theme.Muted);
                if (i == page)
                {
                    if (!side[i].Font.Bold)
                    {
                        var old = side[i].Font;
                        side[i].Font = new Font(old, FontStyle.Bold);
                        if (!ReferenceEquals(old, Theme.Body)) old.Dispose();
                    }
                }
                else if (side[i].Font.Bold)
                {
                    var old = side[i].Font;
                    side[i].Font = new Font(old, FontStyle.Regular);
                    if (!ReferenceEquals(old, Theme.Body)) old.Dispose();
                }
            }
            title.Text = Loc.T(Steps[page]); back.Enabled = page > 0 && page < Steps.Length - 1; next.Text = Loc.T("Continue >");
            switch (page)
            {
                case 0:
                    note.Text = Loc.T("The 1401 Assistant helps you install macOS on this PC, the way Boot Camp put Windows on a Mac.\r\n\r\n" +
                        "It checks this PC, builds the startup files macOS needs for your exact hardware, shows BIOS settings based on your scan and startup files, " +
                        "and makes a macOS install stick. Windows stays as it is. Nothing about this PC is sent anywhere.\r\n\r\n" +
                        "You need: an internet connection and a USB stick of 4 GB or more that can be erased.\r\n\r\n" +
                        "1401 is new and may not work on every PC. If it does not work on yours, set up OpenCore by hand with the guide below; " +
                        "the NullMoth app works on any OpenCore setup.");
                    Show(ocLink, logLink); var miss = Engine.Missing(); if (miss != null) { note.Text = miss; next.Enabled = false; } else next.Enabled = true;
                    break;
                case 1:
                    note.Text = Loc.T(scanned ? "This PC was checked. Continue, or check again." : "1401 reads this PC's hardware (processor, board, graphics, network, storage) and its ACPI tables. This takes about a minute.");
                    next.Text = Loc.T(scanned ? "Continue >" : "Check this PC"); Show(facts, log); next.Enabled = true; break;
                case 2:
                    note.Text = Loc.T(built ? summary.Split(new[] { "\r\n" }, StringSplitOptions.None)[0] : "Pick macOS 15 Sequoia or macOS 26 Tahoe below. 1401 builds the startup files (OpenCore EFI) for that version and checks them with OpenCore's own validator. Downloads OpenCore and drivers.");
                    next.Text = Loc.T(built ? "Continue >" : "Build"); var onPage = new List<Control> { facts, log, osPick, expDrivers, persistNvram, externalTarget, newIdentity, utbPick };
                    // Prepare / Finish belong to a build whose plan is "turn VMD off"; Undo is there for as long as Prepare has run
                    if (built && StorageVmdPlan()) { onPage.Add(storPrepare); onPage.Add(storFinish); }
                    if (StoragePrepared()) { if (!onPage.Contains(storPrepare)) { onPage.Add(storPrepare); onPage.Add(storFinish); } onPage.Add(storUndo); }
                    Show(onPage.ToArray()); StorageButtons(); next.Enabled = scanned;
                    if (built) { log.Text = summary; log.SelectionStart = 0; log.ScrollToCaret(); }
                    break;
                case 3:
                    if (showingPrerequisites)
                    {
                        title.Text = Loc.T("Firmware prerequisites");
                        note.Text = Loc.T("Review storage requirements before building. No EFI or firmware changes are made by this page. Return to the check or build when finished.");
                        Show(guide); next.Enabled = true; next.Text = Loc.T("Return >");
                        if (firmwareGuideFile != null && File.Exists(firmwareGuideFile)) guide.Navigate(firmwareGuideFile);
                    }
                    else
                    {
                        note.Text = Loc.T("These BIOS suggestions follow your scan and startup files. Check menu names in the exact board manual, then take a photo before restarting.");
                        Show(guide); next.Enabled = built;
                        if (guideFile != null && File.Exists(guideFile)) guide.Navigate(guideFile);
                    }
                    break;
                case 4:
                    note.Text = Loc.T("Plug in the USB stick that will become the macOS installer. EVERYTHING on it is erased.\r\n" +
                        "1401 downloads macOS from Apple onto it and adds the startup files") + Loc.T(summary.Contains("NVIDIA") ? " and the NullMoth NVIDIA driver." : ".");
                    next.Text = Loc.T(written ? "Continue >" : "Erase and create");
                    // the ARM apps request is acted on after the NVIDIA driver is set up, so only a stick that carries it offers it
                    if (V3Kit() != "" && summary.Contains("NVIDIA")) Show(disks, refresh, saveZip, armApps, goldenGate, fullInstaller, recoveryPick, bar, log); else
                    if (summary.Contains("NVIDIA")) Show(disks, refresh, saveZip, armApps, fullInstaller, recoveryPick, bar, log); else Show(disks, refresh, saveZip, fullInstaller, recoveryPick, bar, log);
                    armApps.Enabled = !written; fullInstaller.Enabled = !written; next.Enabled = true; FillDisks(); ShowPrebuildReport(); ProbeApple(); break;
                case 5:
                    note.Text = Loc.T("The macOS stick is ready.\r\n\r\n1. Restart and open your board's boot menu (the key is in your BIOS steps), then choose the stick.\r\n" +
                        "2. In the 1401 boot menu choose \"Install macOS\" and follow Apple's installer. The screen can stay still for up to two minutes while macOS is read from the stick: do not restart.\r\n" +
                        "3. When macOS is running, open the NullMoth folder on the stick and run 1401.app to finish the NVIDIA driver.");
                    next.Text = Loc.T("Close"); Show(); next.Enabled = true; break;
            }
            LayoutBody(); LayoutFooter();
        }
    }
}
