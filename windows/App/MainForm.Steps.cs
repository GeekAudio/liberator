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
        async Task PrepareFirmwareGuide()
        {
            firmwareGuideFile = null;
            if (!scanned || scanDir == null || scanRunId == null) return;
            var target = Path.Combine(Engine.Work, "Firmware-prerequisites-" + scanRunId + ".html");
            busy = true; next.Enabled = false;
            try
            {
                int rc = await Engine.Run("p1401.guide --bios-only " + Engine.Q(Path.Combine(scanDir, "Report.json")) +
                    " --run-id " + scanRunId + " --html " + Engine.Q(target), Say);
                    ReportSaveStatus();
                if (rc == 0 && File.Exists(target)) firmwareGuideFile = target;
                else Say(Loc.T("Firmware review could not be generated. No EFI or firmware was changed. The build refusal still includes storage preparation guidance."));
            }
            catch (Exception) { Say(Loc.T("Firmware review is unavailable. No EFI or firmware was changed; use the storage guidance in the build refusal.")); }
            finally { busy = false; next.Enabled = true; }
        }

        // The companion file for this app's own version. A folder kept across updates holds every version, and the first
        // by name was used: a 1.8 app passed the 1.7 driver, and "1.10.0" sorts before "1.9.0". This version's
        // file first, then the highest version present.
        static string Companion(string prefix, string suffix)
        {
            if (!Directory.Exists(Engine.NullMothDir)) return null;
            var files = Directory.GetFiles(Engine.NullMothDir, prefix + "*" + suffix);
            var own = Application.ProductVersion.Split('+')[0];
            var exact = files.FirstOrDefault(f => string.Equals(Path.GetFileName(f), prefix + own + suffix, StringComparison.OrdinalIgnoreCase));
            if (exact != null) return exact;
            return files.OrderByDescending(f =>
            {
                var name = Path.GetFileName(f);
                Version v;
                return Version.TryParse(name.Substring(prefix.Length, Math.Max(0, name.Length - prefix.Length - suffix.Length)), out v) ? v : new Version(0, 0);
            }).FirstOrDefault();
        }

        // A stick's record of its last failed start: the newest opencore-*.txt, and the two newest panic-*.txt macOS saves
        // there (ApplePanic; a backtrace names the kext to switch off). bootfix.py reads them in the build.
        static List<string> StickBootLogs(IEnumerable<string> roots)
        {
            var files = new List<string>();
            foreach (var root in roots.Distinct(StringComparer.OrdinalIgnoreCase))
            {
                try
                {
                    // Send logs moves what it sent into NullMoth\sent-logs, so a build after sending found no log and the
                    // fix for the failure it recorded never ran (Zen 4/5 sticks still stopping at EB.MM.AKM). Both
                    // places count; OpenCore names its logs by date, so the newest name is the last start.
                    var dirs = new[] { root, Path.Combine(root, "NullMoth", "sent-logs") }.Where(Directory.Exists).ToList();
                    var newest = dirs.SelectMany(d => Directory.GetFiles(d, "opencore-*.txt"))
                                     .OrderByDescending(f => Path.GetFileName(f), StringComparer.OrdinalIgnoreCase).FirstOrDefault();
                    if (newest != null) files.Add(newest);
                    files.AddRange(dirs.SelectMany(d => Directory.GetFiles(d, "panic-*.txt"))
                                       .OrderByDescending(f => Path.GetFileName(f), StringComparer.OrdinalIgnoreCase).Take(2));
                }
                catch (Exception) { }   // best effort: crash reports are an extra; the log send goes on without them
            }
            return files;
        }

        // Asks the 1401 release which version is newest. Offline or rate-limited ("unknown") never blocks anyone.
        async void CheckAppVersion()
        {
            string have = Application.ProductVersion.Split('+')[0];
            var lines = new List<string>();
            int rc = await Engine.Run("p1401.nullmoth appcheck " + Engine.Q(have), l => { lock (lines) lines.Add(l); });
            string result = lines.LastOrDefault(l => l.StartsWith("RESULT ")) ?? "";
            if (rc != 0 || !result.StartsWith("RESULT newer ")) return;
            mustUpdate = result.Substring("RESULT newer ".Length).Trim();
            AskToUpdate(have);
        }

        void AskToUpdate(string have)
        {
            if (MessageBox.Show(this, "This is 1401 " + have + ". 1401 " + mustUpdate + " is out, and it fixes problems that stop older " +
                                "versions. 1401 has to update before it builds or writes anything.\r\n\r\nUpdate now?",
                                "1401 - Update needed", MessageBoxButtons.OKCancel) == DialogResult.OK) UpdateApp();
        }

        // Whether Apple's download is reachable from this network, asked when the stick step opens and before a stick is
        // chosen (p1401/apple_reach.py holds the logic and the texts; this only shows its answer). A refused or cut
        // recovery download offers Apple's full installer instead. Nothing here touches a stick.
        // What will and will not work on this PC, said once in plain words before the macOS download starts. The list is made by
        // p1401/prebuild_report.py from the saved scan (the same sentences the build notes use); this only prints it.
        bool prebuildShown;
        async void ShowPrebuildReport()
        {
            if (prebuildShown || written || scanDir == null) return;
            var scan = Path.Combine(scanDir, "Report.json");
            if (!File.Exists(scan)) return;
            prebuildShown = true;
            string json = null;
            var keptReport = Engine.LastReport;
            try { await Engine.Run("p1401.prebuild_report " + Engine.Q(scan) + " " + darwin, line => { if (line.StartsWith("PREBUILD ")) json = line.Substring(9); }); }
            catch (Exception) { return; }
            finally { Engine.LastReport = keptReport; }
            if (json == null) return;
            System.Collections.ArrayList rows;
            try { rows = new JavaScriptSerializer { MaxJsonLength = int.MaxValue }.Deserialize<System.Collections.ArrayList>(json); }
            catch (Exception) { return; }
            Say(Loc.T("What will and will not work on this PC:"));
            foreach (var o in rows)
            {
                var r = o as Dictionary<string, object>;
                if (r == null) continue;
                string tag = "" + r["outcome"] == "works" ? "OK" : "" + r["outcome"] == "needs-dongle" ? "NEEDS AN ADAPTER" : "" + r["outcome"] == "unsupported" ? "NOT SUPPORTED" : "NOT TESTED";
                Say(tag + ": " + r["part"] + " - " + Loc.T("" + r["why"]) + (("" + r["fix"]).Length > 0 ? " " + Loc.T("" + r["fix"]) : ""));
            }
        }

        string reachedFor;
        async void ProbeApple()
        {
            if (written || reachedFor == darwin) return;
            reachedFor = darwin;
            string reach = null;
            var keptReport = Engine.LastReport;   // the probe must not replace the saved report of the build before it
            try { await Engine.Run("p1401.apple_reach " + darwin, line => { if (line.StartsWith("REACH ")) reach = line.Substring(6); }); }
            catch (Exception) { return; }
            finally { Engine.LastReport = keptReport; }
            if (reach == null) return;
            Dictionary<string, object> r;
            try { r = new JavaScriptSerializer().Deserialize<Dictionary<string, object>>(reach); }
            catch (Exception) { return; }
            string state = "" + r["state"], text = "" + r["text"];
            if (state == "ok") { Say(Loc.T(text)); return; }
            Say(Loc.T(text));
            if (r.ContainsKey("offer_full_installer") && r["offer_full_installer"] is bool offer && offer && fullInstaller.Visible && !fullInstaller.Checked)
            {
                var yes = MessageBox.Show(this, Loc.T(text) + "\r\n\r\n" + Loc.T("Use Apple's full installer for this stick? It needs a stick of 32 GB or more."),
                    "1401", MessageBoxButtons.YesNo, MessageBoxIcon.Question);
                if (yes == DialogResult.Yes) fullInstaller.Checked = true;
            }
        }

        async void OnNext()
        {
            if (busy) return;
            if (mustUpdate != null) { AskToUpdate(Application.ProductVersion.Split('+')[0]); return; }
            if (page == 3 && showingPrerequisites)
            {
                showingPrerequisites = false; Go(prerequisiteReturnPage); return;
            }
            if (page == 0) { Go(1); return; }
            // The PC restarted since Check this PC ran (a firmware change needs one): that report is history.
            bool rechecking = page == 1 && scanned && ScanEvidence.OlderThanThisBoot(scanDir);
            if (rechecking) scanned = built = false;
            if (page == 1 && !scanned)
            {
                if (SystemChecks.UnderWine()) { Say(Loc.T(SystemChecks.WineMessage)); return; }
                busy = true; next.Enabled = false; log.Clear();
                if (rechecking) Say(Loc.T("This PC restarted since it was checked; checking it again."));
                scanRunId = Guid.NewGuid().ToString("N");
                scanDir = ScanEvidence.RunDirectory(Engine.Work, scanRunId);
                ScanEvidence.Remember(Engine.Work, scanRunId);
                Say(Loc.T("Checking this PC..."));
                var scanLines = new List<string>();
                int rc = await Engine.Run("p1401.scan " + Engine.Q(scanDir) + " --run-id " + scanRunId, l => { scanLines.Add(l); Say(l); });
                ReportSaveStatus();
                busy = false; next.Enabled = true;
                if (rc != 0)
                {
                    Say(Loc.T("The check failed. The lines above say why."));
                    OfferOperationReport("check");
                    return;
                }
                // The hardware map rides along with the scan it belongs to, in the same folder as
                // Report.json, so the identifiers that decide whether a card is supported travel with
                // every report the user sends. Off the UI thread: enumerating the device tree through WMI
                // takes seconds on a full desktop and would freeze the window for all of them.
                // It never fails the check - WriteTo reports its own trouble as the line it returns.
                Say(await Task.Run(() => HardwareMap.WriteTo(scanDir)));
                scanned = true; LoadFacts(); await PrepareFirmwareGuide(); Say(Loc.T("Done.")); Go(1); return;
            }
            if (page == 2 && !built)
            {
                ownEfi = false;
                busy = true; next.Enabled = false; log.Clear();
                efiDir = Path.Combine(Engine.Work, "efi");
                var rep = Path.Combine(scanDir, "Report.json"); var acpi = Path.Combine(scanDir, "ACPI");
                var lines = new List<string>();
                Say(Loc.T("Building the startup files for this PC..."));
                // A stick that already failed to boot says why in its newest OpenCore log; the build reads it (bootfix.py).
                var roots = new List<string>(stickRoots);
                foreach (var d in DriveInfo.GetDrives())
                {
                    try { if (d.DriveType == DriveType.Removable && d.IsReady) roots.Add(d.RootDirectory.FullName); }
                    catch (Exception) { }   // best effort: a removable drive that cannot be read is skipped
                }
                var logFiles = StickBootLogs(roots);
                buildLogFiles.Clear(); buildLogFiles.UnionWith(logFiles);
                var bootLogs = string.Concat(logFiles.Select(f => " --boot-log " + Engine.Q(f)));
                var stoppedFile = Path.Combine(Engine.Work, "stopped-at.txt");
                try { if (File.Exists(stoppedFile)) bootLogs += " --stopped-at " + Engine.Q(File.ReadAllText(stoppedFile).Trim()); } catch (Exception) { }   // best effort: the stopped-at note is an extra for the report
                if (bootLogs.Length > 0) Say(Loc.T("Using the last startup log on the stick to adjust this build."));
                int rc = await Engine.Run("p1401 build " + Engine.Q(rep) + " " + Engine.Q(acpi) + " " + Engine.Q(efiDir) + " --json --macos " + PickedDarwin(osPick.SelectedIndex) + (IsMac27(osPick.SelectedIndex) ? " --v3-kit " + Engine.Q(V3Kit()) : "") + (osPick.SelectedIndex >= OlderStart() ? " --legacy" : "") + (expDrivers.Checked ? " --experimental-drivers" : "") + (utbMapDir.Length > 0 ? " --utbmap " + Engine.Q(utbMapDir) : "") + (persistNvram.Checked ? " --persistent-nvram-amd" : "") + (externalTarget.Checked ? " --external-target" : "") + (newIdentity.Checked ? " --new-identity" : "") + bootLogs, l => { lines.Add(l); });
                ReportSaveStatus();
                busy = false; next.Enabled = true;
                var json = string.Join("\n", lines.SkipWhile(l => !l.TrimStart().StartsWith("{")));
                try
                {
                    var r = new JavaScriptSerializer { MaxJsonLength = int.MaxValue }.Deserialize<Dictionary<string, object>>(json);
                    if (rc != 0 || !(r["ok"] is bool) || !(bool)r["ok"])
                    {
                        object error;
                        var detail = r.TryGetValue("error", out error) ? "" + error : "";
                        Say(Loc.T("The build stopped: ") + (string.IsNullOrWhiteSpace(detail) ? Loc.F("Engine exit code {0}.", rc) : detail));
                        // the whole engine output, so a user can post it in a bug report
                        OfferOperationReport("build");
                        return;
                    }
                    var mv = "" + r["macos_version"]; macosFull = mv; darwin = mv.Split('.')[0];
                    var notices = r["notices"] as System.Collections.ArrayList;
                    // The notices that follow come from the engine in English and are shown verbatim: they name cards,
// chips and driver versions by their real identifiers, so translating them would misreport what the
// scan found. Only the sentence this app writes is localized.
                    summary = "macOS " + MacName(darwin) + Loc.T(" for this PC, as a ") + r["smbios"] + Loc.T(". The startup files passed OpenCore's own check.");
                    if (notices != null) foreach (var n in notices) if (IsSupportNotice("" + n)) summary += "\r\n" + n;
                    // drives macOS cannot see (Intel VMD / RAID): the plan's steps and the BIOS path join the summary
                    storageKind = "";
                    object planObj;
                    var plan = r.TryGetValue("storage_plan", out planObj) ? planObj as Dictionary<string, object> : null;
                    if (plan != null && plan.ContainsKey("kind"))
                    {
                        storageKind = "" + plan["kind"];
                        summary += "\r\n" + Loc.T(storageKind == "vmd-off"
                            ? "This PC's drives are behind Intel VMD, which macOS cannot read. Plan:" : "Install macOS on a drive macOS can see. Plan:");
                        var steps = plan.ContainsKey("steps") ? plan["steps"] as System.Collections.ArrayList : null;
                        if (steps != null) { int n = 1; foreach (var st in steps) summary += "\r\n  " + (n++) + ". " + st; }
                        if (storageKind == "vmd-off") summary += "\r\n" + Loc.T("BIOS: ") + plan["bios_path"] + "\r\n" + Loc.T("Or tick \"Install macOS on an external drive\" above and build again.");
                    }
                    // settings taken from boots of the same processor that got past the hand-off (known_machines.json), and the USB map
                    var changes = r.ContainsKey("policy_changes") ? r["policy_changes"] as System.Collections.ArrayList : null;
                    if (changes != null)
                        foreach (var c in changes)
                        {
                            var rec = c as Dictionary<string, object>;
                            object rule, after, why;
                            if (rec == null || !rec.TryGetValue("rule", out rule)) continue;
                            if ("" + rule == "known-machine" && rec.TryGetValue("after", out after) && rec.TryGetValue("why", out why))
                                summary += "\r\n" + Loc.T("Setting known to work on this processor: ") + after + " (" + why + ")";
                            else if ("" + rule == "usb-map-import" && rec.TryGetValue("why", out why) && rec.TryGetValue("after", out after))
                                summary += "\r\n" + Loc.T("USB port map: ") + after + (("" + after) == "not used" ? " - " + why : "");
                        }
                    built = true; showingPrerequisites = false;
                }
                catch (Exception e) { Say(Loc.F("Could not read the build result ({0}). The saved operation report includes the engine output.", e.GetType().Name)); foreach (var l in lines.Take(40)) Say(l); OfferOperationReport("build"); return; }
                guideFile = Path.Combine(Engine.Work, "BIOS-steps.html");
                await Engine.Run("p1401.guide " + Engine.Q(rep) + " " + Engine.Q(Path.Combine(efiDir, "EFI", "OC", "config.plist")) + " --macos " + macosFull + " --html " + Engine.Q(guideFile), Say);
                ReportSaveStatus();
                Say("Done."); Go(2); return;
            }
            if (page == 4 && !built) { Go(2); return; }
            if (page == 4 && !written)
            {
                var d = disks.SelectedItem as UsbDisk;
                if (d == null) { MessageBox.Show(this, Loc.T("Plug in a USB stick and press Refresh."), "1401"); return; }
                // The build reads a failed start's log only from a stick that was plugged in while it ran. Most people
                // plug the stick in here, after the build, and erasing it deletes that log. WAS: AMD PCs that stopped in
                // boot.efi were rebuilt with the same settings every time, because their log never reached the build.
                var picked = d.Letters.Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries).Select(l => l + "\\").ToList();
                if (!ownEfi && StickBootLogs(picked).Any(f => !buildLogFiles.Contains(f)))
                {
                    stickRoots.Clear(); stickRoots.AddRange(picked);
                    Say(Loc.T("This stick holds the log of a start that did not finish. Building again with it before the stick is erased."));
                    built = false; Go(2); OnNext(); return;
                }
                var ok = MessageBox.Show(this, Loc.F("Erase {0}", d) + Loc.F(" and make it the macOS installer?\r\n\r\nEverything on it will be lost."),
                    Loc.T("1401 - erase this stick?"), MessageBoxButtons.YesNo, MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2);
                if (ok != DialogResult.Yes) return;
                busy = true; next.Enabled = false; refresh.Enabled = false; log.Clear(); bar.Value = 0;
                // the full macOS installer: fetched and verified BEFORE the stick is erased, so a failed download costs nothing
                string fullPkg = null;
                if (fullInstaller.Checked && fullInstaller.Visible)
                {
                    if (osPick.SelectedIndex >= OlderStart())
                    {
                        // Apple's full installer is fetched for macOS 15 and 26 only; an older release installs from its recovery image
                        busy = false; next.Enabled = true; refresh.Enabled = true;
                        MessageBox.Show(this, Loc.T("Apple's full installer is available here for macOS 15 and 26 only. Turn the option off to write an experimental older release."), "1401", MessageBoxButtons.OK, MessageBoxIcon.Information);
                        return;
                    }
                    if (d.Size < 28000000000UL)   // a stick sold as 32 GB holds about 29.8 GiB (#173); same number as fullinstaller.MIN_STICK
                    {
                        busy = false; next.Enabled = true; refresh.Enabled = true;
                        MessageBox.Show(this, Loc.T("The full macOS installer needs a stick of 32 GB or more. Pick a larger stick or turn the option off."), "1401", MessageBoxButtons.OK, MessageBoxIcon.Information);
                        return;
                    }
                    var dir = Path.Combine(Engine.Work, "full-installer");
                    Say(Loc.T("Downloading and checking Apple's full macOS installer first. The stick is not touched yet."));
                    int frc = await Engine.Run("p1401.fullinstaller fetch " + darwin + " " + Engine.Q(dir), Say);
                    fullPkg = Path.Combine(dir, "InstallAssistant.pkg");
                    if (frc != 0 || !File.Exists(fullPkg))
                    {
                        busy = false; next.Enabled = true; refresh.Enabled = true;
                        Say(Loc.T("The full macOS installer could not be downloaded and checked, so nothing was erased. Turn the option off to write the usual online installer."));
                        return;
                    }
                }
                var args = "p1401.usbwriter write " + d.Number + " " + Engine.Q(efiDir) + " " + darwin;
                if (fullPkg != null) args += " --full-installer " + Engine.Q(fullPkg);
                if (recoveryDir.Length > 0) args += " --recovery-dir " + Engine.Q(recoveryDir);
                // the stick itself, not only its number: Windows can renumber it before or during the write
                args += " --stick-id " + Engine.Q(d.UniqueId) + " --stick-size " + d.Size + " --stick-name " + Engine.Q(d.Name);
                var pkg = Companion("nullmoth-nvidia-", ".tar.gz");
                if (pkg != null) args += " --driver " + Engine.Q(pkg);
                var mac = Companion("1401-Mac-", ".zip");
                if (mac != null) args += " --extra " + Engine.Q(mac);
                var report = Path.Combine(scanDir, "Report.json");
                if (File.Exists(report)) args += " --profile " + Engine.Q(report);
                if (d.Size > 256UL * 1024 * 1024 * 1024) args += " --allow-large";
                if (armApps.Checked && armApps.Visible) args += " --arm-apps";
                var writeLines = new List<string>();
                int rc = await Engine.Run(args, l => { writeLines.Add(l); Say(l); });
                // The stick holds a Mac or Windows partition (an older macOS installer, or a disk with a system on it).
                // Name what is there and ask once more; only an explicit Yes erases it.
                var found = writeLines.FirstOrDefault(l => l.Contains("1401-OS-PARTITIONS:"));
                if (rc != 0 && found != null)
                {
                    var what = found.Substring(found.IndexOf("1401-OS-PARTITIONS:") + 19).Trim();
                    var again = MessageBox.Show(this, "This stick is not empty: " + what + "\r\n\r\nThat is usually an old macOS installer, but it can also be a Mac backup or a Mac or Windows system. Erase it anyway?",
                        "1401 - erase what is on this stick?", MessageBoxButtons.YesNo, MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2);
                    if (again == DialogResult.Yes) rc = await Engine.Run(args + " --erase-os-partitions", Say);
                }
                ReportSaveStatus();
                busy = false; next.Enabled = true; refresh.Enabled = true;
                // Windows renumbers USB sticks; a stale number in this list made every retry fail the same way.
                if (rc != 0 && writeLines.Any(l => l.Contains("1401-DISK-RENUMBERED"))) FillDisks();
                // The startup files came from an earlier check of this PC. Write was the only button left and every retry
                // stopped the same way: build again from the current check.
                if (rc != 0 && writeLines.Any(l => l.Contains("The scan changed after the EFI was built")))
                {
                    Say(Loc.T("The startup files were built from an earlier check of this PC. Building them again for this check."));
                    built = false; Go(2); OnNext(); return;
                }
                if (rc != 0) { Say(Loc.T("Writing the stick did not finish. The saved report includes the writer output; partial changes to the selected stick may remain.")); OfferOperationReport("write"); return; }
                written = true; bar.Value = 100; Go(5); return;
            }
            if (page == 5) { Close(); return; }
            Go(page + 1);
        }

        // A folder left by an earlier run may hold read-only files; clear the flag first, and if Windows still holds it, use a fresh name
        void Wipe(string dir)
        {
            if (!Directory.Exists(dir)) return;
            try
            {
                foreach (var f in Directory.GetFileSystemEntries(dir, "*", SearchOption.AllDirectories)) File.SetAttributes(f, FileAttributes.Normal);
                Directory.Delete(dir, true);
            }
            catch (Exception) { Directory.Move(dir, dir + "-old-" + DateTime.Now.Ticks); }
        }

        void LoadFacts()
        {
            facts.Items.Clear();
            try
            {
                var r = new JavaScriptSerializer { MaxJsonLength = int.MaxValue }.Deserialize<Dictionary<string, object>>(File.ReadAllText(Path.Combine(scanDir, "Report.json")));
                Action<string, string> add = (k, v) => facts.Items.Add(new ListViewItem(new[] { k, v }));
                var mb = r.ContainsKey("Motherboard") ? r["Motherboard"] as Dictionary<string, object> : null;
                if (mb != null) add(Loc.T("Board"), "" + mb["Name"]);
                var cpu = r.ContainsKey("CPU") ? r["CPU"] as Dictionary<string, object> : null;
                if (cpu != null) add(Loc.T("Processor"), "" + (cpu.ContainsKey("Processor Name") ? cpu["Processor Name"] : cpu["Manufacturer"]));
                var gpu = r.ContainsKey("GPU") ? r["GPU"] as Dictionary<string, object> : null;
                if (gpu != null) foreach (var g in gpu) add(Loc.T("Graphics"), g.Key);
                var net = r.ContainsKey("Network") ? r["Network"] as Dictionary<string, object> : null;
                if (net != null) foreach (var n in net) add(Loc.T("Network"), n.Key);
            }
            catch (Exception e) { Say(Loc.T("Could not read the report: ") + e.Message); }
        }

        string Self()
        {
            var root = Path.GetPathRoot(Application.ExecutablePath) ?? "";
            return root.Length >= 2 ? root.Substring(0, 2).ToUpperInvariant() : "";
        }

        // WAS synchronous on the UI thread: Windows' storage WMI provider can take tens of seconds (card readers, sleeping
        // drives), and the whole page froze with a busy cursor ("I can't do anything on that page"). It now runs on a
        // worker with a 30 s bound. It also hid every stick under 15 GB while the writer needs 2 GiB (1401 writes Apple's ~1 GB
        // recovery image, not the full installer), so 8 GB sticks read as "not detected". The floor now matches usbwriter.MIN_DISK.
        const ulong MinStick = 2UL * 1024 * 1024 * 1024;

        async void FillDisks()
        {
            if (listing) return;
            listing = true; disks.Items.Clear(); refresh.Enabled = false; bool nextWas = next.Enabled; next.Enabled = false;
            Say(Loc.T("Looking for USB sticks..."));
            var skipped = new List<string>(); List<UsbDisk> found = null; string err = null;
            var self = Self();
            var t = Task.Run(() => Disks.ListUsb(skipped));
            if (await Task.WhenAny(t, Task.Delay(30000)) != t)
                err = Loc.T("Windows did not answer the USB disk list within 30 seconds. Unplug card readers and other USB drives, then press Refresh.");
            else if (t.IsFaulted) err = Loc.T("Could not list USB sticks: ") + t.Exception.GetBaseException().Message;
            else found = t.Result;
            var why = new List<string>(t.IsCompleted && !t.IsFaulted ? skipped : new List<string>());
            foreach (var d in found ?? new List<UsbDisk>())
            {
                if (self.Length == 2 && d.Letters.ToUpperInvariant().Contains(self)) { why.Add(d + Loc.T(": 1401 is running from it")); continue; }
                if (d.Size < MinStick) { why.Add(d + Loc.T(": too small, 1401 needs 2 GB")); continue; }
                disks.Items.Add(d);
            }
            if (err != null) Say(err);
            if (disks.Items.Count > 0) { disks.SelectedIndex = 0; Say(Loc.F("Found {0} USB stick(s).", disks.Items.Count)); }
            else if (err == null)
            {
                Say(Loc.T("No USB stick found. Plug one in (4 GB or more, not the stick 1401 runs from) and press Refresh."));
                if (why.Count > 0) { Say(Loc.T("Disks 1401 saw and left out:")); foreach (var w in why) Say("  " + w); }
            }
            listing = false; refresh.Enabled = !busy; if (page == 4) next.Enabled = nextWas && !busy;
        }
    }
}
