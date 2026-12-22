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
        // People also boot EFIs they assembled themselves (or with other tools). The engine's efidoctor runs 1401's own
        // rules on that config: missing files, kext order, the NVIDIA driver's settings, the laptop GPU fix, and what the
        // stick's last failed boot log says. It shows what it would change and writes only after the user agrees, keeping
        // a backup of the old config next to it.
        async void CheckOwnEfi()
        {
            if (busy) return;
            string root;
            using (var pick = new FolderBrowserDialog { Description = Loc.T("Select the drive or folder that holds your EFI folder") })
            {
                if (pick.ShowDialog(this) != DialogResult.OK) return;
                root = pick.SelectedPath;
            }
            var args = "p1401.efidoctor " + Engine.Q(root) + " --macos " + PickedDarwin(osPick.SelectedIndex);
            var rep = scanDir == null ? null : Path.Combine(scanDir, "Report.json");
            if (rep != null && File.Exists(rep)) args += " --report " + Engine.Q(rep);
            try
            {
                var newest = Directory.GetFiles(Path.GetPathRoot(root), "opencore-*.txt").OrderByDescending(f => f).FirstOrDefault();
                if (newest != null) args += " --boot-log " + Engine.Q(newest);
            }
            catch (Exception) { }   // best effort: the boot log is an extra for the report
            busy = true;
            var lines = new List<string>();
            int rc = await Engine.Run(args, l => { lock (lines) lines.Add(l); });
            busy = false;
            var text = string.Join("\r\n", lines.Where(l => l.StartsWith("  ")));
            if (rc == 0) { MessageBox.Show(this, Loc.T("Your EFI passed every check 1401 makes.\r\n\r\n") + text, "1401", MessageBoxButtons.OK, MessageBoxIcon.Information); OfferOwnEfi(root); return; }
            bool fixable = lines.Any(l => l.StartsWith("  needs fixing"));
            if (!fixable) { MessageBox.Show(this, Loc.T("1401 found problems it cannot fix by itself:\r\n\r\n") + text, "1401", MessageBoxButtons.OK, MessageBoxIcon.Warning); return; }
            if (MessageBox.Show(this, text + Loc.T("\r\n\r\nFix these in your config.plist now? The current one is kept as a backup next to it."),
                                "1401", MessageBoxButtons.YesNo, MessageBoxIcon.Question) != DialogResult.Yes) return;
            busy = true; lines.Clear();
            rc = await Engine.Run(args + " --fix", l => { lock (lines) lines.Add(l); });
            busy = false;
            MessageBox.Show(this, string.Join("\r\n", lines.Where(l => l.StartsWith("  "))), "1401",
                            MessageBoxButtons.OK, rc == 0 ? MessageBoxIcon.Information : MessageBoxIcon.Warning);
            if (rc == 0) OfferOwnEfi(root);
        }

        // A user's own EFI that passed (or was fixed by) the checks above can make the installer stick instead of a 1401
        // build: it is copied into the work folder, so writing the stick never touches the user's original. For macOS 27
        // the v3 kit then turns the copy into macOS 27 startup files (the same step a build and Golden Gate use); if the
        // kit cannot, nothing is written. Needs this PC checked first.
        async void OfferOwnEfi(string root)
        {
            if (!scanned || busy) return;
            string src = null;
            foreach (var c in new[] { Path.Combine(root, "EFI"), root })
                if (File.Exists(Path.Combine(c, "OC", "config.plist"))) { src = c; break; }
            if (src == null) return;
            int pick = osPick.SelectedIndex;
            var mac = PickedDarwin(pick);
            if (MessageBox.Show(this, Loc.F("Make the macOS {0} installer stick with this EFI instead of one 1401 builds?", MacName(mac)),
                                "1401", MessageBoxButtons.YesNo, MessageBoxIcon.Question) != DialogResult.Yes) return;
            var dir = Path.Combine(Engine.Work, "efi");
            try
            {
                // The copy is made beside the work folder first and swapped in when it is complete. The EFI being
                // offered can be the one already in the work folder: deleting that folder first deleted the source,
                // and a copy that failed half-way left no EFI at all.
                var fresh = dir + ".own";
                if (Directory.Exists(fresh)) Directory.Delete(fresh, true);
                CopyTree(src, Path.Combine(fresh, "EFI"));
                if (!File.Exists(Path.Combine(fresh, "EFI", "OC", "config.plist")))
                    throw new IOException("the copy has no OC\\config.plist");
                if (Directory.Exists(dir)) Directory.Delete(dir, true);
                Directory.Move(fresh, dir);
            }
            catch (Exception e) { Say(Loc.F("Could not copy your EFI ({0}). Nothing was changed.", e.Message)); return; }
            if (IsMac27(pick))
            {
                busy = true;
                var lines = new List<string>();
                var rep = Path.Combine(scanDir, "Report.json");
                int rc = await Engine.Run("p1401.efidoctor " + Engine.Q(dir) + " --v3-kit " + Engine.Q(V3Kit()) + " --report " + Engine.Q(rep), l => { lock (lines) lines.Add(l); });
                busy = false;
                if (rc != 0)
                {
                    MessageBox.Show(this, Loc.T("Your EFI could not be made into macOS 27 startup files:\r\n\r\n") + string.Join("\r\n", lines.Where(l => l.StartsWith("  "))),
                                    "1401", MessageBoxButtons.OK, MessageBoxIcon.Warning);
                    return;
                }
            }
            efiDir = dir; darwin = mac; macosFull = mac + ".99.99";
            summary = Loc.F("macOS {0} with your own EFI from {1}, checked by 1401.", MacName(mac), src);
            ownEfi = true; built = true; written = false; showingPrerequisites = false;
            Go(2);
        }

        static void CopyTree(string from, string to)
        {
            // Links are skipped (junctions, symbolic links, mount points): a folder link in someone else's EFI would copy
            // files from elsewhere on this PC onto the stick, and a link back to a parent never ends.
            Directory.CreateDirectory(to);
            foreach (var f in Directory.GetFiles(from))
                // files are copied whatever their attributes: a cloud-synced folder marks ordinary files as reparse
                // points, and skipping those made an EFI with nothing in it
                File.Copy(f, Path.Combine(to, Path.GetFileName(f)), true);
            foreach (var d in Directory.GetDirectories(from))
                if ((File.GetAttributes(d) & FileAttributes.ReparsePoint) == 0) CopyTree(d, Path.Combine(to, Path.GetFileName(d)));
        }

        internal async void OfferStickLogs(bool asked)
        {
            if (IsDisposed || Disposing || !IsHandleCreated) return;
            var found = new List<string>();
            var configs = new List<string>();
            var provenance = new List<string>();   // "not built by 1401" / "edited after 1401 built it", per stick
            // asked from the link: the last failed build's log on this PC goes too
            {
                try { found.AddRange(DurableReport.Find(Engine.Work).Where(f => asked || Path.GetFileName(f).Contains("-crash-"))); }
                catch (Exception error) { Say(Loc.F("Saved reports could not be listed ({0}, code {1}). Check access to the app data folder; existing files were retained.", error.GetType().Name, error.HResult)); }
            }
            var bl = Path.Combine(Engine.Work, "build-log.txt");
            if (asked && File.Exists(bl)) found.Add(bl);
            var scanLog = Path.Combine(Engine.Work, "scan-log.txt");
            if (asked && File.Exists(scanLog)) found.Add(scanLog);
            var evidence = asked ? ScanEvidence.Find(Engine.Work, scanRunId, true) : null;
            if (evidence != null) found.Insert(0, evidence.Path);
            var crash = Path.Combine(Engine.Work, "crash-log.txt");   // written by Program.cs when 1401 itself crashed
            if (File.Exists(crash)) found.Add(crash);
            foreach (var d in DriveInfo.GetDrives())
            {
                try
                {
                    if (d.DriveType != DriveType.Removable || !d.IsReady) continue;
                    found.AddRange(Directory.GetFiles(d.RootDirectory.FullName, "panic-*.txt"));
                    found.AddRange(Directory.GetFiles(d.RootDirectory.FullName, "opencore-*.txt").OrderByDescending(f => f).Take(3));
                    // four stick logs ended at Apple's hand-off to the kernel and named no hardware
                    // or settings, so nothing in them could be fixed. The config that booted goes with them, serials removed.
                    var cfg = Path.Combine(d.RootDirectory.FullName, "EFI", "OC", "config.plist");
                    if (found.Any(f => Path.GetPathRoot(f) == d.RootDirectory.FullName) && File.Exists(cfg))
                    {
                        var safe = Path.Combine(Engine.Work, "stick-config-" + d.Name.TrimEnd('\\', ':') + ".txt");
                        File.WriteAllText(safe, RedactConfig(File.ReadAllText(cfg)));
                        configs.Add(safe);
                        var prov = StickProvenance(d.RootDirectory.FullName, cfg);
                        if (prov.Length > 0) provenance.Add(prov);
                        var board = StickBoard(d.RootDirectory.FullName);
                        if (board.Length > 0) provenance.Add(board);
                    }
                }
                catch (Exception) { }   // best effort: a stick whose board cannot be read is left out of the provenance
            }
            if (found.Count == 0)
            {
                if (asked) MessageBox.Show(this, Loc.T("No logs were found. Plug in the USB stick 1401 made (the one you started macOS from) and try again."),
                                           "1401", MessageBoxButtons.OK, MessageBoxIcon.Information);
                return;
            }
            found = found.Where(f => DurableReport.IsLocal(Engine.Work, f)).Concat(configs).Concat(found.Where(f => !DurableReport.IsLocal(Engine.Work, f))).Distinct().Take(6).ToList();   // the site takes 30 uploads per hour from one address
            // most sticks now reach the macOS kernel and then stop with nothing written (a hang leaves no panic
            // file), so the line the screen stopped on is the one fact the logs cannot hold. Optional; same two clicks.
            string screen;
            var ask = AskSend(
                Loc.F("1401 found {0} diagnostic file{1} (available scan/build evidence and startup logs from attached sticks).\r\n\r\n" +
                "These retain available failure and hardware observations. 1401 is sending them to nullmothsystems.com so the bug can be found and fixed. " +
                "They hold what OpenCore and macOS printed while starting, and the stick's OpenCore settings with serial numbers removed. " +
                "An included scan receipt records saved Windows hardware observations, even if the check failed; it does not prove this PC or the attached stick has that hardware. Nothing else on this PC is sent.\r\n\r\nClick Send to send them now, or Cancel to keep them locally.",
                found.Count, found.Count == 1 ? "" : Loc.T("s")),
                out screen);
            // what to change comes first, sent or not, and before the logs are moved off the stick. p1401.diagnose reads
            // the stick logs, the line typed above and this PC's scan, and names each failure class measured in the stick
            // logs with the steps that got those PCs past it (it replaced a dialog that knew only EB.MM.AKM).
            await ShowStickFixes(found, screen);
            if (IsDisposed || Disposing) return;
            if (ask != DialogResult.OK) return;
            var what = "startup log from the stick" + (screen.Length > 0 ? "; screen stopped at: " + screen : "")
                       + (provenance.Count > 0 ? "; " + string.Join("; ", provenance) : "");
            // the dialog only for a foreign EFI: 1401 Mac setup itself edits the config it boots from, so "changed after"
            // is normal after a driver install and stays a note in the upload
            if (provenance.Any(x => x.Contains("not built by 1401")))
                MessageBox.Show(this, string.Join("\r\n\r\n", provenance.Where(x => x.Contains("not built by 1401"))) + "\r\n\r\nBuild the stick again with 1401: it makes the OpenCore settings this PC needs. "
                                + "A stick made elsewhere, or edited afterwards, cannot be fixed from its logs.", "1401", MessageBoxButtons.OK, MessageBoxIcon.Information);
            // the next build reads it too (bootfix.after_handoff): a hang after OpenCore leaves no file, only this line
            if (screen.Length > 0) { try { File.WriteAllText(Path.Combine(Engine.Work, "stopped-at.txt"), screen); } catch (Exception) { } }   // best effort: the stopped-at file is an extra; the send does not depend on it
            var ids = new List<string>();
            var batch = NewBatch();
            foreach (var f in found)
            {
                var localWhat = DurableReport.IsLocal(Engine.Work, f) ? "saved local operation report; original app version is recorded in the payload; not current-PC identity proof" : what;
                var id = Send(f, Path.GetFileName(f).EndsWith(".json", StringComparison.OrdinalIgnoreCase) ? Path.GetFileName(f) + ".txt" : Path.GetFileName(f), localWhat + (evidence != null && f == evidence.Path ? (evidence.CurrentRun ? "; this scan run; not macOS qualification" : "; saved prior scan; not current-PC or attached-stick identity proof") : ""), batch);
                if (id == null) continue;
                ids.Add(id);
                try
                {
                    if (f == bl || f == scanLog || DurableReport.IsLocal(Engine.Work, f) || (evidence != null && f == evidence.Path) || configs.Contains(f)) continue;
                    if (f == crash) { File.Move(crash, crash + ".sent-" + DateTime.Now.ToString("yyyyMMdd-HHmmss")); continue; }
                    var sent = Path.Combine(Path.GetPathRoot(f), "NullMoth", "sent-logs"); Directory.CreateDirectory(sent);
                    File.Move(f, Path.Combine(sent, Path.GetFileName(f)));
                }
                catch (Exception) { }   // best effort: a sent file that cannot be moved aside is offered again next time
            }
            MessageBox.Show(this, ids.Count > 0 ? Loc.T("Sent ") + ids.Count + Loc.T(" log(s). Report ID ") + string.Join(", ", ids) + Loc.T(" - mention it in the NullMoth Discord if you ask for help.")
                                                : Loc.T("The logs could not be sent: ") + lastSendError + Loc.T("\r\nThey are still where they were; try again with Scan for logs and send them."),
                            "1401", MessageBoxButtons.OK, MessageBoxIcon.Information);
        }

        async Task ShowStickFixes(List<string> found, string screen)
        {
            var logs = found.Where(x => Path.GetFileName(x).StartsWith("opencore-", StringComparison.OrdinalIgnoreCase)).ToList();
            if (logs.Count == 0 && screen.Length == 0) return;
            var args = "p1401.diagnose" + string.Concat(logs.Select(f => " --log " + Engine.Q(f)));
            // typed text: Q escapes quotes but a trailing backslash would eat the closing one
            if (screen.Length > 0) args += " --stopped " + Engine.Q(screen.Replace("\\", "/").Replace("\"", "'"));
            var report = scanDir == null ? null : Path.Combine(scanDir, "Report.json");
            if (report != null && File.Exists(report)) args += " --report " + Engine.Q(report);
            var lines = new List<string>();
            int rc = await Engine.Run(args, l => { lock (lines) lines.Add(l); });
            if (IsDisposed || Disposing) return;
            var shown = lines.Where(l => l.StartsWith("  ")).Select(l => l.Substring(2)).ToList();
            if (rc != 0) { Say(Loc.F("The stick logs could not be read for fixes (code {0}); they can still be sent.", rc)); return; }
            if (shown.Count == 0) return;
            MessageBox.Show(this, Loc.T("What to change before you start from the stick again:") + "\r\n\r\n" + string.Join("\r\n", shown).Trim(),
                            "1401", MessageBoxButtons.OK, MessageBoxIcon.Information);
        }

        // The Mac identity OpenCore gives this PC (serial, board serial, UUID, ROM) is the only personal part of a config.
        // A stick log is only worth fixing when 1401 built the EFI that produced it. A Ryzen 9 5900X stick hung at
        // AppleACPICPU running a hand-made EFI whose AMD patches all stop at macOS 10.15. 1401 writes NullMoth\system-profile.json
        // with the SHA-256 of every EFI file it built, so a missing profile means "not 1401's" and a changed config hash
        // means "edited after 1401 built it".
        static string StickProvenance(string root, string configPath)
        {
            try
            {
                var profile = Path.Combine(root, "NullMoth", "system-profile.json");
                if (!File.Exists(profile)) return "this stick's OpenCore EFI was not built by 1401";
                var text = File.ReadAllText(profile);
                var key = "\"OC/config.plist\":";
                var at = text.IndexOf(key, StringComparison.Ordinal);
                if (at < 0) return "";
                var q1 = text.IndexOf('"', at + key.Length);
                var q2 = q1 < 0 ? -1 : text.IndexOf('"', q1 + 1);
                if (q1 < 0 || q2 < 0) return "";
                var want = text.Substring(q1 + 1, q2 - q1 - 1);
                string have;
                using (var sha = System.Security.Cryptography.SHA256.Create())
                using (var fs = File.OpenRead(configPath))
                    have = BitConverter.ToString(sha.ComputeHash(fs)).Replace("-", "").ToLowerInvariant();
                return have == want ? "" : "this stick's OpenCore config was changed after 1401 built it";
            }
            catch (Exception) { return ""; }
        }

        // A stick log that ends at EXITBS:START looks the same whether that boot froze or went on, and the upload names
        // no board, so freezes could only be grouped by CPU (known_machines.json). The board and CPU the stick was built
        // for come from the stick's own NullMoth/system-profile.json, so the per-board quirk table can be mined.
        internal static string StickBoard(string root)
        {
            try
            {
                var profile = Path.Combine(root, "NullMoth", "system-profile.json");
                if (!File.Exists(profile) || new FileInfo(profile).Length > 1 << 20) return "";
                var value = new JavaScriptSerializer().DeserializeObject(File.ReadAllText(profile)) as Dictionary<string, object>;
                if (value == null) return "";
                Func<string, string> field = k => value.TryGetValue(k, out var v) && v is string s
                    ? System.Text.RegularExpressions.Regex.Replace(s, @"[\x00-\x1f;]", " ").Trim() : "";
                var board = field("board"); var cpu = field("cpu");
                if (board.Length == 0 && cpu.Length == 0) return "";
                return "stick built for board: " + (board.Length > 0 ? board : "?") + ", cpu: " + (cpu.Length > 0 ? cpu : "?");
            }
            catch (Exception) { return ""; }
        }

        static string RedactConfig(string xml)
        {
            // <data> must stay valid base64 or the uploaded config no longer parses as a plist (every 1.0.5 copy)
            const string keys = @"(<key>(SystemSerialNumber|MLB|BoardSerialNumber|ChassisSerialNumber|SystemUUID|ROM|SerialNumber)</key>\s*";
            xml = System.Text.RegularExpressions.Regex.Replace(xml, keys + @"<string>)[^<]*(</string>)", "${1}REMOVED${3}");
            return System.Text.RegularExpressions.Regex.Replace(xml, keys + @"<data>)[^<]*(</data>)", "${1}AAAAAAAA${3}");
        }

        DialogResult AskSend(string text, out string screen)
        {
            using (var f = new Form { AutoScaleDimensions = new SizeF(96F, 96F), AutoScaleMode = AutoScaleMode.Dpi,
                                      Text = Loc.T("1401 - sending the startup logs"), FormBorderStyle = FormBorderStyle.FixedDialog,
                                      MaximizeBox = false, MinimizeBox = false, StartPosition = FormStartPosition.CenterParent,
                                      ClientSize = new Size(520, 380), Font = Theme.Body, AutoScroll = true })
            {
                f.SuspendLayout();
                const int margin = 14, contentWidth = 492;
                var msg = new Label { Text = text, Font = Theme.Body, AutoSize = true, MaximumSize = new Size(contentWidth, 0), Left = margin, Top = 12 };
                var q = new Label { Text = Loc.T("Optional: the last line on the screen when it stopped (for example \"PCI configuration begin\"):"),
                                    Font = Theme.Body, AutoSize = true, MaximumSize = new Size(contentWidth, 0), Left = margin };
                q.Top = msg.Bottom + 12;
                var box = new TextBox { Left = margin, Top = q.Bottom + 8, Width = contentWidth, MaxLength = 300 };
                var buttonTop = box.Bottom + 16;
                var send = new Button { Text = Loc.T("Send"), DialogResult = DialogResult.OK, Width = 84, Anchor = AnchorStyles.Bottom | AnchorStyles.Right };
                var cancel = new Button { Text = Loc.T("Cancel"), DialogResult = DialogResult.Cancel, Width = 84, Anchor = AnchorStyles.Bottom | AnchorStyles.Right };
                int requiredHeight = buttonTop + Math.Max(send.Height, cancel.Height) + 14;
                f.ClientSize = new Size(520, Math.Max(380, Math.Min(640, requiredHeight)));
                send.Left = f.ClientSize.Width - margin - send.Width - cancel.Width - 8; send.Top = f.ClientSize.Height - margin - send.Height;
                cancel.Left = f.ClientSize.Width - margin - cancel.Width; cancel.Top = send.Top;
                f.Controls.AddRange(new Control[] { msg, q, box, send, cancel });
                f.AcceptButton = send; f.CancelButton = cancel;
                f.ResumeLayout(false); f.PerformLayout();
                var r = f.ShowDialog(this);
                screen = (box.Text ?? "").Replace("\r", " ").Replace("\n", " ").Trim();
                return r;
            }
        }

        // macOS 27 is offered only with the NullMoth v3 kit: a local folder (named by NULLMOTH_V3_KIT) holding the
        // macOS 27 kexts and v3-kit.json. No public build carries one, so no public build lists macOS 27.
        static string V3Kit()
        {
            var dir = Environment.GetEnvironmentVariable("NULLMOTH_V3_KIT") ?? "";
            try { return dir != "" && File.Exists(Path.Combine(dir, "v3-kit.json")) ? dir : ""; } catch (Exception) { return ""; }
        }

        // The experimental older releases in picker order (newest first), and the Darwin major of each.
        static readonly string[] OlderNames = { "macOS 14 Sonoma", "macOS 13 Ventura", "macOS 12 Monterey", "macOS 11 Big Sur",
            "macOS 10.15 Catalina", "macOS 10.14 Mojave", "macOS 10.13 High Sierra", "macOS 10.12 Sierra", "OS X 10.11 El Capitan",
            "OS X 10.10 Yosemite", "OS X 10.9 Mavericks", "OS X 10.8 Mountain Lion", "Mac OS X 10.7 Lion" };
        // Picker index -> Darwin major: 0 = macOS 15 (24), 1 = macOS 26 (25), then macOS 27 (27) when a v3 kit is on this PC,
        // then the older releases 23 down to 11.
        static int OlderStart() { return V3Kit() != "" ? 3 : 2; }
        static bool IsMac27(int index) { return V3Kit() != "" && index == 2; }
        internal static string PickedDarwin(int index)
        {
            if (index == 1) return "25";
            if (IsMac27(index)) return "27";
            int s = OlderStart();
            if (index >= s && index < s + OlderNames.Length) return (23 - (index - s)).ToString();
            return "24";
        }
        static string MacName(string d)
        {
            switch (d) { case "27": return "macOS 27"; case "25": return "Tahoe"; case "24": return "Sequoia"; case "23": return "Sonoma"; case "22": return "Ventura"; case "21": return "Monterey";
                case "20": return "Big Sur"; case "19": return "Catalina"; case "18": return "Mojave"; case "17": return "High Sierra"; case "16": return "Sierra";
                case "15": return "El Capitan"; case "14": return "Yosemite"; case "13": return "Mavericks"; case "12": return "Mountain Lion"; case "11": return "Lion";
                default: return d; }
        }
    }
}
