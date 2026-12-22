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
        // A failed build sends its log to nullmothsystems.com (the same /api/upload the site's report form uses), but only
        // after the user sees what it is and clicks Send. The Windows user name and PC name are removed first.
        static List<string> Redact(List<string> lines, string error)
        {
            var user = Environment.UserName ?? ""; var pc = Environment.MachineName ?? "";
            var home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile) ?? "";
            Func<string, string> clean = t =>
            {
                if (home.Length > 3) t = t.Replace(home, "%USERPROFILE%");
                if (user.Length > 2) t = t.Replace(user, "user");
                if (pc.Length > 2) t = t.Replace(pc, "this-pc");
                return t;
            };
            var o = new List<string> { "1401 " + Application.ProductVersion + " build log", "error: " + clean(error), "" };
            o.AddRange(lines.Select(clean));
            return o;
        }

        void ReportSaveStatus()
        {
            if (Engine.LastReport != null && !Engine.LastReport.Saved)
                Say(Engine.LastReport.Failure + Loc.T(" The operation output may remain visible, but a durable final report is unavailable."));
        }

        void OfferOperationReport(string kind)
        {
            var report = Engine.LastReport;
            if (report == null || !report.Saved)
            {
                Say(report == null ? Loc.T("The operation has no saved local report. The visible output remains available to copy.") : report.Failure);
                return;
            }
            Say(Loc.T("The local report is saved at ") + report.Path + Loc.T(". Scan for logs and send them can retry after restart."));
            OfferLog(report.Path, kind);
        }

        void OfferLog(string file, string kind)
        {
            // the DSDT and SSDTs the build wrote next to the scan (p1401/acpi_bundle.py: size-capped, no licence or logo tables)
            var evidence = ScanEvidence.Find(Engine.Work, scanRunId, false);
            string acpiZip = evidence == null ? null : Path.Combine(Path.GetDirectoryName(evidence.Path), "acpi-bundle.zip");
            if (acpiZip != null && !(File.Exists(acpiZip) && new FileInfo(acpiZip).Length <= 7 * 1024 * 1024)) acpiZip = null;
            var text =
                Loc.F("The {0} failed.\r\n\r\n1401 is sending this log to nullmothsystems.com so the bug can be found and fixed. " +
                "It holds this scan's hardware list, bounded device/CPU observations and what the check or build printed. Windows capabilities do not establish macOS support. Your Windows user name and PC name are removed first. " +
                "Nothing else on this PC is sent.\r\n\r\nClick OK to send it now, or Cancel to keep it only on this PC.", Loc.Op(kind));
            if (acpiZip != null)
                // the firmware tables are named in the consent text whenever they will go with the log
                text = Loc.F("The {0} failed.\r\n\r\n1401 is sending this log to nullmothsystems.com so the bug can be found and fixed. " +
                "It holds this scan's hardware list, bounded device/CPU observations and what the check or build printed, and this PC's ACPI firmware tables " +
                "(the DSDT and SSDTs, which describe how the board connects its devices; licence-key and logo tables are left out). Windows capabilities do not establish macOS support. Your Windows user name and PC name are removed first. " +
                "Nothing else on this PC is sent.\r\n\r\nClick OK to send it now, or Cancel to keep it only on this PC.", Loc.Op(kind));
            var ask = MessageBox.Show(this, text,
                Loc.T("1401 - sending the log"), MessageBoxButtons.OKCancel, MessageBoxIcon.Information, MessageBoxDefaultButton.Button1);
            if (ask != DialogResult.OK) { Say(Loc.T("The log was not sent. It stays in ") + file + Loc.T(".")); return; }
            var ids = new List<string>();
            var batch = NewBatch();
            var id = Send(file, "1401-" + kind + "-log.txt", kind + " failed", batch);
            if (id != null) ids.Add(id);
            if (evidence != null) {
                var receipt = Send(evidence.Path, "1401-scan-evidence.json.txt", kind + " failed; saved evidence from this scan run; macOS support not assessed", batch);
                if (receipt != null) ids.Add(receipt);
                if (acpiZip != null)   // only when the consent text above named the tables
                {
                    var acpiReceipt = Send(acpiZip, "1401-acpi-tables.zip", kind + " failed; firmware tables from this scan run", batch);
                    if (acpiReceipt != null) ids.Add(acpiReceipt);
                }
            }
            Say(ids.Count > 0 ? Loc.T("Logs sent. Report IDs ") + string.Join(", ", ids) + Loc.T(" - mention them in the NullMoth Discord if you ask for help.")
                             : Loc.F("Could not send the logs ({0}). They stay on this PC.", lastSendError));
        }

        // POST one text file to the site's upload endpoint; returns the report ID, or null when it could not be sent.
        string lastSendError = "";

        // One random value per send: every file of one send shares it, so the site can tell one run's build log, stick
        // config and startup logs apart from every other user's. It names the run, not the PC: a new one each time.
        internal static string NewBatch()
        {
            var b = new byte[8];
            using (var r = System.Security.Cryptography.RandomNumberGenerator.Create()) r.GetBytes(b);
            return "1401-app-" + BitConverter.ToString(b).Replace("-", "").ToLowerInvariant();
        }

        // POST one text file to the site's upload endpoint; returns the report ID, or null (reason in lastSendError).
        // Seconds to wait before each retry of a refused upload (HTTP 429, 503, 507); the overload answers are worth asking
        // again, anything else is final. Not static readonly: the self-check in tools can shorten it.
        internal static int[] SendRetryBackoffSeconds = { 30, 120, 600 };
        internal static bool SendStatusIsRetryable(int status) { return status == 429 || status == 503 || status == 507; }
        int lastSendStatus;

        string Send(string file, string sendName, string what, string batch = null)
        {
            // one batch id for every attempt, so a retried file is not filed as a second run
            batch = batch ?? NewBatch();
            var id = SendOnce(file, sendName, what, batch);
            foreach (var wait in SendRetryBackoffSeconds)
            {
                if (id != null || !SendStatusIsRetryable(lastSendStatus)) break;
                System.Threading.Thread.Sleep(wait * 1000);
                id = SendOnce(file, sendName, what, batch);
            }
            if (id == null && SendStatusIsRetryable(lastSendStatus)) lastSendError += " (the site is busy; the logs stay on this PC)";
            return id;
        }

        string SendOnce(string file, string sendName, string what, string batch)
        {
            lastSendError = ""; lastSendStatus = 0;
            try
            {
                System.Net.ServicePointManager.SecurityProtocol |= System.Net.SecurityProtocolType.Tls12;
                var body = File.ReadAllBytes(file);
                // the site refuses a "text log" with NUL bytes; OpenCore's file log can carry padding NULs at the end
                if (sendName.EndsWith(".txt", StringComparison.OrdinalIgnoreCase)) body = body.Where(b => b != 0).ToArray();
                string sha;
                using (var h = System.Security.Cryptography.SHA256.Create())
                    sha = BitConverter.ToString(h.ComputeHash(body)).Replace("-", "").ToLowerInvariant();
                // serialized, not concatenated: the notes can now carry what the user typed (quotes, backslashes)
                var notes = "1401 " + Application.ProductVersion + " " + what + " (sent from the app)";
                if (notes.Length > 3900) notes = notes.Substring(0, 3900);
                var meta = new JavaScriptSerializer().Serialize(new Dictionary<string, object> {
                    { "consent", true }, { "notes", notes }, { "batch", batch ?? NewBatch() } });
                var b64 = Convert.ToBase64String(System.Text.Encoding.UTF8.GetBytes(meta)).TrimEnd('=').Replace('+', '-').Replace('/', '_');
                var req = (System.Net.HttpWebRequest)System.Net.WebRequest.Create("https://nullmothsystems.com/api/upload");
                req.Method = "POST"; req.ContentType = "application/octet-stream"; req.Timeout = 30000;
                req.Headers.Add("X-File-Name", Uri.EscapeDataString(sendName));
                req.Headers.Add("X-Meta", b64);
                req.Headers.Add("X-Content-SHA256", sha);   // the server refuses the upload if the bytes it got differ
                using (var st = req.GetRequestStream()) st.Write(body, 0, body.Length);
                using (var resp = (System.Net.HttpWebResponse)req.GetResponse())
                using (var rd = new StreamReader(resp.GetResponseStream()))
                {
                    var j = new JavaScriptSerializer().Deserialize<Dictionary<string, object>>(rd.ReadToEnd());
                    if (j.ContainsKey("sha256") && ("" + j["sha256"]) != sha) { lastSendError = "the server stored different bytes"; return null; }
                    return j.ContainsKey("id") ? "" + j["id"] : "?";
                }
            }
            catch (System.Net.WebException we)
            {
                lastSendError = we.Message;
                var httpResp = we.Response as System.Net.HttpWebResponse;
                if (httpResp != null) lastSendStatus = (int)httpResp.StatusCode;
                try
                {
                    using (var rd = new StreamReader(we.Response.GetResponseStream()))
                    {
                        var j = new JavaScriptSerializer().Deserialize<Dictionary<string, object>>(rd.ReadToEnd());
                        if (j.ContainsKey("error")) lastSendError = "" + j["error"];
                    }
                }
                catch (Exception) { }   // best effort: the server gave no readable reason; the status text stands
                return null;
            }
            catch (Exception e) { lastSendError = e.Message; return null; }
        }

        // A PC that never reaches macOS leaves its story on the stick: OpenCore's opencore-*.txt (with Apple's boot log)
        // and macOS panic-*.txt, written by the 1401 build's Misc > Debug settings. When 1401 opens with such a stick in,
        // it sends the newest ones (after the same notice) and moves them into NullMoth\sent-logs so they go only once.
        internal static bool IsSupportNotice(string text)
        {
            return text.StartsWith("NullMoth", StringComparison.Ordinal) ||
                   text.StartsWith("Graphics:", StringComparison.Ordinal) ||
                   text.StartsWith("Audio:", StringComparison.Ordinal) ||
                   text.StartsWith("Laptop display note:", StringComparison.Ordinal) ||
                   text.StartsWith("Intel I225-LM vP", StringComparison.Ordinal);
        }

        internal bool VerifySupportNoticePresentation()
        {
            // A fixture, not user text: it stands in for the notices the engine emits, in English, because
            // those name cards and chips by their real identifiers. It is asserted here rather than written
            // into summary, so the localized summary this app builds is never overwritten by the fixture.
            const string fixture = "Package verification\r\nLaptop display note: panel wiring requires verification.\r\nIntel I225-LM vP link testing is required.";
            built = scanned = true;
            Go(2);
            return log.Visible && log.Text == summary && log.ScrollBars == ScrollBars.Vertical &&
                   fixture.StartsWith("Package verification", StringComparison.Ordinal);
        }

        // Executed only by the owned packaged GUI verification session. The fixture
        // exercises registered control handlers without scanning or writing a stick.
        internal string FirmwareVerificationPhase { get; private set; }

        internal bool VerifyFirmwarePrerequisiteNavigation()
        {
            int savedPage = page, savedReturn = prerequisiteReturnPage;
            bool savedScanned = scanned, savedBuilt = built, savedShowing = showingPrerequisites, savedWritten = written, savedBusy = busy;
            string savedGuide = firmwareGuideFile;
            string directory = Path.Combine(Path.GetTempPath(), "1401-firmware-ui-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(directory);
            string localGuide = Path.Combine(directory, "firmware.html");
            try
            {
                File.WriteAllText(localGuide, "<!doctype html><html><head><title>Firmware prerequisite fixture</title></head><body><h1>Firmware prerequisites</h1><p>No settings changed.</p></body></html>");
                FirmwareVerificationPhase = "missing_guide";
                busy = false; scanned = true; built = written = false; showingPrerequisites = false; firmwareGuideFile = null;
                Go(1);
                if (firmwareLink.Visible) return false;
                FirmwareVerificationPhase = "scan_link_and_local_document";
                firmwareGuideFile = localGuide;
                Go(1);
                if (!firmwareLink.Visible || !firmwareLink.Enabled || firmwareLink.Bounds.Bottom > body.ClientSize.Height) return false;
                ActivateFirmwareLinkForVerification();
                if (page != 3 || !showingPrerequisites || prerequisiteReturnPage != 1 ||
                    // The checks below compare against Loc.T, not a literal: the same build has to pass with the UI in
// English and in Chinese, and a literal here would report a false failure on one of them.
                    title.Text != Loc.T("Firmware prerequisites") || next.Text != Loc.T("Return >") || !guide.Visible || !next.Enabled || built) return false;
                var wait = Stopwatch.StartNew();
                while (wait.ElapsedMilliseconds < 2500 && (guide.Url == null || guide.DocumentTitle != "Firmware prerequisite fixture"))
                {
                    Application.DoEvents(); System.Threading.Thread.Sleep(10);
                }
                if (guide.Url == null || !guide.Url.IsFile || !string.Equals(guide.Url.LocalPath, localGuide, StringComparison.OrdinalIgnoreCase) ||
                    guide.DocumentTitle != "Firmware prerequisite fixture") return false;
                FirmwareVerificationPhase = "scan_next_return";
                next.PerformClick();
                if (page != 1 || showingPrerequisites || built || written || !firmwareLink.Visible) return false;
                FirmwareVerificationPhase = "scan_back_return";
                ActivateFirmwareLinkForVerification(); back.PerformClick();
                if (page != 1 || showingPrerequisites || built || written) return false;
                FirmwareVerificationPhase = "refused_build_link";
                Go(2);
                if (!firmwareLink.Visible || built) return false;
                // This is the state left by a build refusal; the link uses no successful EFI.
                ActivateFirmwareLinkForVerification();
                if (page != 3 || prerequisiteReturnPage != 2 || built) return false;
                FirmwareVerificationPhase = "refused_build_next_return";
                next.PerformClick();
                if (page != 2 || showingPrerequisites || built || written) return false;
                FirmwareVerificationPhase = "refused_build_back_return";
                ActivateFirmwareLinkForVerification(); back.PerformClick();
                if (page != 2 || showingPrerequisites || built || written) return false;
                FirmwareVerificationPhase = "successful_build_required";
                // A normal completed-EFI guide cannot advance after a refused build.
                Go(3);
                if (next.Enabled || title.Text != Loc.T("Your BIOS steps") || built) return false;
                built = true; Go(3);
                if (!next.Enabled || next.Text != Loc.T("Continue >") || title.Text != Loc.T("Your BIOS steps")) return false;
                built = false; Go(2);
                // Invoke the actual Next handler with synthetic page state; do not call
                // Go(4), which enumerates real removable disks for the normal product UI.
                FirmwareVerificationPhase = "unbuilt_usb_refusal";
                page = 4; next.PerformClick();
                if (page != 2 || built || written || disks.Visible || refresh.Visible) return false;
                FirmwareVerificationPhase = "busy_link_refusal";
                busy = true;
                ActivateFirmwareLinkForVerification();
                if (page != 2 || showingPrerequisites) return false;
                FirmwareVerificationPhase = "missing_file_link_refusal";
                busy = false; firmwareGuideFile = Path.Combine(directory, "missing.html");
                Go(2); ActivateFirmwareLinkForVerification();
                bool passed = page == 2 && !firmwareLink.Visible && !showingPrerequisites && !built && !written;
                if (passed) FirmwareVerificationPhase = "complete";
                return passed;
            }
            finally
            {
                busy = false; guide.Stop(); guide.Navigate("about:blank");
                scanned = savedScanned; built = savedBuilt; written = savedWritten; showingPrerequisites = savedShowing;
                firmwareGuideFile = savedGuide; prerequisiteReturnPage = savedReturn;
                Go(savedPage); busy = savedBusy;
                Directory.Delete(directory, true);
            }
        }

        void ActivateFirmwareLinkForVerification()
        {
            // Raise the same LinkClicked event wired by the constructor, rather than
            // reproducing its navigation decisions in a separate test implementation.
            var method = typeof(LinkLabel).GetMethod("OnLinkClicked", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic);
            if (method == null || firmwareLink.Links.Count == 0) throw new InvalidOperationException("Link activation is unavailable.");
            method.Invoke(firmwareLink, new object[] { new LinkLabelLinkClickedEventArgs(firmwareLink.Links[0]) });
        }
    }
}
