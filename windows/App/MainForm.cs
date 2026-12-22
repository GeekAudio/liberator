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
    partial class MainForm : Form
    {
        // Every step title goes through Loc: the sidebar and the page heading are the same string,
        // so the nav can't drift from the page. Untranslated steps fall back to the English wording.
        static readonly string[] Steps = { "Introduction", "Check this PC", "Build the Mac setup", "Your BIOS steps", "Create the macOS stick", "Done" };
        int page;
        readonly Label[] side = new Label[Steps.Length];
        readonly GlassPanel body = new GlassPanel();
        readonly GlassPanel foot = new GlassPanel();
        readonly GlassPanel nav = new GlassPanel();
        readonly Label headTitle = new Label();
        readonly Timer sky = new Timer { Interval = 100 };
        readonly Label title = new Label(), note = new Label();
        readonly Button back = new Button(), next = new Button();
        readonly TextBox log = new TextBox();
        readonly ProgressBar bar = new ProgressBar();
        readonly ComboBox disks = new ComboBox();
        // The macOS the user picks: index 0 = macOS 15 Sequoia (Darwin 24), 1 = macOS 26 Tahoe (Darwin 25),
        // 2 = macOS 27 (Darwin 27), listed only when a NullMoth v3 kit is on this PC (see V3Kit).
        readonly ComboBox osPick = new ComboBox();
        // Off unless the user ticks it: the community AMD RDNA 4 display driver and the MediaTek Wi-Fi driver are
        // unproven on most of the hardware they claim, and each takes over something the machine needs to be usable.
        readonly CheckBox expDrivers = new CheckBox();
        // Off unless the user ticks it. Ticked, the stick's NullMoth\system-profile.json carries an "opt_in" request that
        // the Mac app honours once, after the NVIDIA driver is set up, through its own signed install and CPU check.
        // Unticked, the stick is written exactly as before.
        readonly CheckBox armApps = new CheckBox();
        // Prepare for Golden Gate (macOS 26 -> 27): on the stick page, and only when a NullMoth v3 kit is on this PC.
        readonly Button goldenGate = new Button();
        // the full macOS installer on a second partition (p1401/fullinstaller.py), and the user's own USB port map (p1401/utbmap.py)
        readonly CheckBox fullInstaller = new CheckBox();
        readonly Button utbPick = new Button(), recoveryPick = new Button();
        string recoveryDir = "";
        // storage the PC hides from macOS (Intel VMD / RAID): the build's plan, and the three Windows preparation steps
        readonly Button storPrepare = new Button(), storFinish = new Button(), storUndo = new Button();
        string storageKind = "";
        static string StoragePrepState()
        {
            return Path.Combine(Environment.GetEnvironmentVariable("LOCALAPPDATA") ?? "", "NullMoth", "1401", "storage-prep.json");
        }
        // Prepare has run when its state file exists: that file is what Undo restores from, and Undo stays visible until it is gone
        static bool StoragePrepared() { try { return File.Exists(StoragePrepState()); } catch (Exception) { return false; } }
        bool StorageVmdPlan() { return storageKind == "vmd-off"; }
        void StorageButtons()
        {
            storPrepare.Enabled = !StoragePrepared() && !busy;
            storFinish.Enabled = StoragePrepared() && !busy;
            storUndo.Enabled = StoragePrepared() && !busy;
        }
        async void RunStorage(string action, string confirm)
        {
            if (confirm != null && MessageBox.Show(this, confirm, "1401", MessageBoxButtons.YesNo, MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2) != DialogResult.Yes) return;
            busy = true; StorageButtons();
            int rc = await Engine.Run("p1401 storage-prep " + action, Say);
            busy = false;
            if (rc != 0) Say(Loc.F("Storage step '{0}' did not finish; read the lines above. Undo puts every value back.", action));
            else if (action == "undo") try { File.Delete(StoragePrepState()); } catch (Exception) { }   // best effort: forgetting the saved state is optional; a leftover file only repeats a reminder
            StorageButtons(); Go(page);
        }
        // build options of the engine that a user may choose (p1401 build --persistent-nvram-amd / --external-target)
        readonly CheckBox persistNvram = new CheckBox(), externalTarget = new CheckBox(), newIdentity = new CheckBox();
        string utbMapDir = "";
        readonly Button refresh = new Button(), saveZip = new Button();
        readonly WebBrowser guide = new WebBrowser();
        readonly LinkLabel ocLink = new LinkLabel();
        readonly LinkLabel logLink = new LinkLabel(), coffeeLink = new LinkLabel(), creditsLink = new LinkLabel();
        readonly LinkLabel drvLink = new LinkLabel();
        readonly LinkLabel appLink = new LinkLabel();
        readonly LinkLabel doctorLink = new LinkLabel();
        readonly LinkLabel firmwareLink = new LinkLabel();
        readonly ListView facts = new ListView();
        bool busy, scanned, built, written, listing, showingPrerequisites, ownEfi;   // ownEfi: the stick gets the user's own EFI
        // The newest 1401 when this one is older (startup check), else null. 61% of a day's 170 failed writes came
        // from versions whose bugs were already fixed (1.1.0 alone: 59), so an old 1401 updates before it builds anything.
        string mustUpdate;
        // Startup logs the last build read, and drive roots it must also read (the picked stick, which may not be Removable).
        readonly HashSet<string> buildLogFiles = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        readonly List<string> stickRoots = new List<string>();
        int prerequisiteReturnPage = 1;
        string firmwareGuideFile;
        string scanDir, scanRunId, efiDir, guideFile, darwin = "24", macosFull = "24.99.99", summary = "";

        public MainForm(bool verificationMode = false)
        {
            // Every bound below is in 96-DPI pixels. On a 150-200 % display (most 4K screens and many laptops) the
            // point-sized fonts grew with the display while the boxes kept their 96-DPI size, so text was cut off.
            // Scale the whole layout with the display, as the Windows Forms designer does for its own forms.
            SuspendLayout();
            // the palette first, so every control below is built in the colours the user last chose
            Glass.LoadPreference(); Theme.Use(Glass.Light);
            DoubleBuffered = true;
            AutoScaleDimensions = new SizeF(96F, 96F); AutoScaleMode = AutoScaleMode.Dpi;
            Text = Loc.T("1401 Assistant");
            Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath);
            ClientSize = new Size(900, 620);
            FormBorderStyle = FormBorderStyle.Sizable; MaximizeBox = true; MinimumSize = new Size(640, 420);
            BackColor = Theme.DeskBg; ForeColor = Theme.Text; Font = Theme.Body;
            StartPosition = FormStartPosition.CenterScreen;
            Shown += (o, e) => FitToWorkingArea();
            if (!verificationMode) Shown += (o, e) => OfferStickLogs(false);
            if (!verificationMode) Shown += (o, e) => CheckAppVersion();

            // The striped glass title bar: "1401 - <step>" and the light/dark switch; Windows keeps its own window buttons.
            var head = new GlassPanel { Dock = DockStyle.Top, Height = 44, BackColor = Color.Transparent, Stripes = true };
            head.Tint = () => Theme.BarTint;
            headTitle.Font = new Font(Theme.Face("Times New Roman"), 13f, FontStyle.Bold); headTitle.ForeColor = Theme.Text;
            headTitle.BackColor = Color.Transparent; headTitle.AutoSize = true; headTitle.Location = new Point(16, 11);
            headTitle.Text = "1401 — " + Loc.T(Steps[0]);
            // placed from the bar's own width each time it changes: anchored before the bar was docked to full width,
            // it sat off the right edge (CI drawing)
            var themeSwitch = new ThemeSwitch();
            head.Resize += (o, e) => themeSwitch.Location = new Point(head.ClientSize.Width - themeSwitch.Width - 16, (head.ClientSize.Height - themeSwitch.Height) / 2);
            themeSwitch.Toggled += (o, e) => { Glass.SetLight(this, !Glass.Light); nav.Invalidate(true); };
            head.Controls.AddRange(new Control[] { headTitle, themeSwitch });

            nav.Dock = DockStyle.Left; nav.Width = 220; nav.BackColor = Color.Transparent; nav.Padding = new Padding(12, 16, 8, 8);
            nav.Tint = () => Theme.GlassTint;
            for (int i = Steps.Length - 1; i >= 0; i--)
            {
                side[i] = new Label { Text = "  " + (i + 1) + ".  " + Loc.T(Steps[i]), Dock = DockStyle.Top, Height = 38, Font = Theme.Body,
                                      ForeColor = Theme.Muted, BackColor = Color.Transparent, TextAlign = ContentAlignment.MiddleLeft };
                nav.Controls.Add(side[i]);
            }
            // the current step sits on a rounded highlight, as in the Mac app's sidebar
            nav.Paint += (o, e) =>
            {
                if (side[page] == null) return;
                var r = side[page].Bounds; r.Inflate(-2, -3);
                e.Graphics.SmoothingMode = System.Drawing.Drawing2D.SmoothingMode.AntiAlias;
                using (var path = Glass.Round(r, 9))
                using (var fill = new SolidBrush(Color.FromArgb(Glass.Light ? 40 : 90, Theme.Purple2)))
                using (var edge = new Pen(Theme.Purple))
                { e.Graphics.FillPath(fill, path); e.Graphics.DrawPath(edge, path); }
            };

            foot.Dock = DockStyle.Bottom; foot.Height = 56; foot.BackColor = Color.Transparent; foot.Tint = () => Theme.BarTint;
            back.Text = Loc.T("< Back"); back.Bounds = new Rectangle(560, 12, 150, 32); Theme.Style(back, false);
            next.Text = Loc.T("Continue >"); next.Bounds = new Rectangle(720, 12, 160, 32); Theme.Style(next);
            back.Click += (s, e) => {
                if (page == 3 && showingPrerequisites) { showingPrerequisites = false; Go(prerequisiteReturnPage); }
                else Go(page - 1);
            }; next.Click += (s, e) => OnNext();
            foot.Controls.AddRange(new Control[] { back, next });

            body.Dock = DockStyle.Fill; body.Padding = new Padding(24, 18, 24, 12); body.BackColor = Color.Transparent; body.AutoScroll = true;
            body.Tint = () => Glass.Light ? Color.FromArgb(120, 250, 247, 255) : Color.FromArgb(105, 8, 3, 16);
            title.Font = Theme.Title; title.ForeColor = Theme.Text; title.AutoSize = false;
            note.AutoSize = true; note.AutoEllipsis = false; note.ForeColor = Theme.Text;
            log.Multiline = true; log.ReadOnly = true; log.ScrollBars = ScrollBars.Vertical; log.BackColor = Theme.LogBg;
            log.ForeColor = Theme.Cyan; log.Font = Theme.Log; log.BorderStyle = BorderStyle.FixedSingle;
            log.Bounds = new Rectangle(24, 330, 620, 140);
            bar.Bounds = new Rectangle(24, 300, 620, 18);
            facts.View = View.Details; facts.FullRowSelect = true; facts.HeaderStyle = ColumnHeaderStyle.Nonclickable;
            facts.BackColor = Theme.Panel; facts.ForeColor = Theme.Text; facts.Font = Theme.Fact;
            facts.Columns.Add("", 170); facts.Columns.Add("", 440); facts.Bounds = new Rectangle(24, 156, 620, 136);
            disks.DropDownStyle = ComboBoxStyle.DropDownList; disks.Bounds = new Rectangle(24, 170, 500, 28);
            disks.BackColor = Theme.Panel; disks.ForeColor = Theme.Text; disks.Font = Theme.Picker;
            refresh.Text = Loc.T("Refresh"); refresh.Bounds = new Rectangle(534, 168, 110, 30); Theme.Style(refresh, false);
            refresh.Click += (s, e) => FillDisks();
            saveZip.Text = Loc.T("Save EFI as zip"); saveZip.Bounds = new Rectangle(534, 204, 110, 30); Theme.Style(saveZip, false);
            saveZip.Click += (s, e) => SaveEfiZip();
            osPick.DropDownStyle = ComboBoxStyle.DropDownList; osPick.Width = 300;
            osPick.BackColor = Theme.Panel; osPick.ForeColor = Theme.Text; osPick.Font = Theme.Picker;
            osPick.Items.AddRange(new object[] { Loc.T("macOS 15 Sequoia"), Loc.T("macOS 26 Tahoe") }); osPick.SelectedIndex = 0;
            if (V3Kit() != "") osPick.Items.Add(Loc.T("macOS 27 (v3 kit, experimental)"));
            // The older releases follow the two supported ones, each marked experimental: their startup files and driver
            // kits were checked against Apple's files for that release and have not been run on a PC (p1401/legacy.py).
            foreach (var older in OlderNames) osPick.Items.Add(Loc.T("Experimental: ") + older);
            // A different pick needs different startup files: drop the finished build so Build runs again.
            osPick.SelectedIndexChanged += (s, e) => { if (built && !busy) { built = false; summary = ""; Go(2); } };
            expDrivers.Text = Loc.T("Include experimental drivers (Wi-Fi, AMD RDNA 4 graphics, USB and power fixes)");
            expDrivers.AutoSize = true; expDrivers.Checked = false;
            expDrivers.BackColor = Color.Transparent; expDrivers.ForeColor = Theme.Text; expDrivers.Font = Theme.Picker;
            // Including them changes which kexts the build carries, so a finished build is no longer the right one.
            expDrivers.CheckedChanged += (s, e) => { if (built && !busy) { built = false; summary = ""; Go(2); } };
            armApps.Text = Loc.T("Also set up ARM apps (opt-in): after macOS starts, 1401 offers to finish setting up ARM app support with one click, if this Mac's processor can run it.");
            armApps.AutoSize = true; armApps.Checked = false;
            armApps.BackColor = Color.Transparent; armApps.ForeColor = Theme.Text; armApps.Font = Theme.Picker;
            goldenGate.Text = Loc.T("Prepare for Golden Gate"); goldenGate.Bounds = new Rectangle(40, 200, 260, 30); Theme.Style(goldenGate, false);
            goldenGate.Click += (s, e) => PrepareGoldenGate();
            fullInstaller.Text = Loc.T("Also put Apple's full macOS installer on the stick (about 18 GB; needs a stick of 32 GB or more). Use it when the installer cannot download macOS inside Recovery: Recovery's memory disk is only about 5 GB.");
            fullInstaller.AutoSize = true; fullInstaller.Checked = false;
            fullInstaller.BackColor = Color.Transparent; fullInstaller.ForeColor = Theme.Text; fullInstaller.Font = Theme.Picker;
            persistNvram.Text = Loc.T("AMD boards: keep iMessage and the startup-disk choice across restarts (emulated NVRAM). Off by default; not yet proven on a real AMD board.");
            externalTarget.Text = Loc.T("Install macOS on an external drive (a USB SSD, or an SSD that is not behind Intel VMD or RAID). Tick this when the PC's own drives are hidden from macOS: the internal drive and Windows are not touched.");
            newIdentity.Text = Loc.T("Make a new serial number for this Mac. Use it when macOS Setup says the Mac belongs to an organization, or Apple will not accept the serial for iMessage. A rebuild keeps the old one otherwise.");
            foreach (var cb in new[] { persistNvram, externalTarget, newIdentity })
            {
                cb.AutoSize = true; cb.Checked = false;
                cb.BackColor = Color.Transparent; cb.ForeColor = Theme.Text; cb.Font = Theme.Picker;
                // either choice changes the startup files, so a finished build is no longer the right one
                cb.CheckedChanged += (s, e) => { if (built && !busy) { built = false; summary = ""; Go(2); } };
            }
            utbPick.Text = Loc.T("Use my own USB port map (UTBMap.kext)...");
            utbPick.AutoSize = true; utbPick.BackColor = Theme.Panel; utbPick.ForeColor = Theme.Text; utbPick.Font = Theme.Picker; utbPick.FlatStyle = FlatStyle.Flat;
            utbPick.Click += (s, e) =>
            {
                if (utbMapDir.Length > 0) { utbMapDir = ""; utbPick.Text = Loc.T("Use my own USB port map (UTBMap.kext)..."); if (built && !busy) { built = false; summary = ""; Go(2); } return; }
                using (var pick = new FolderBrowserDialog { Description = Loc.T("Select the UTBMap.kext folder made for this board. It replaces the default USB map; a folder that holds a program is refused.") })
                {
                    if (pick.ShowDialog(this) != DialogResult.OK) return;
                    utbMapDir = pick.SelectedPath;
                    utbPick.Text = Loc.F("USB port map: {0} (click to go back to the default)", Path.GetFileName(utbMapDir));
                    if (built && !busy) { built = false; summary = ""; Go(2); }
                }
            };
            recoveryPick.Text = Loc.T("Use a macOS recovery image I downloaded (a folder with BaseSystem.dmg and BaseSystem.chunklist)...");
            recoveryPick.AutoSize = true; recoveryPick.BackColor = Theme.Panel; recoveryPick.ForeColor = Theme.Text; recoveryPick.Font = Theme.Picker; recoveryPick.FlatStyle = FlatStyle.Flat;
            recoveryPick.Click += (s, e) =>
            {
                if (recoveryDir.Length > 0) { recoveryDir = ""; recoveryPick.Text = Loc.T("Use a macOS recovery image I downloaded (a folder with BaseSystem.dmg and BaseSystem.chunklist)..."); return; }
                using (var pick = new FolderBrowserDialog { Description = Loc.T("Select the folder that holds BaseSystem.dmg and BaseSystem.chunklist. Every part of the image is checked against Apple's signed chunklist while it is copied, so no internet is needed for the image.") })
                {
                    if (pick.ShowDialog(this) != DialogResult.OK) return;
                    recoveryDir = pick.SelectedPath;
                    recoveryPick.Text = Loc.F("Recovery image from {0} (click to go back to downloading it)", Path.GetFileName(recoveryDir));
                }
            };
            storPrepare.Text = Loc.T("Prepare Windows"); storFinish.Text = Loc.T("Finish (after the BIOS change)"); storUndo.Text = Loc.T("Undo the preparation");
            foreach (var b in new[] { storPrepare, storFinish, storUndo })
            { b.AutoSize = true; b.BackColor = Theme.Panel; b.ForeColor = Theme.Text; b.Font = Theme.Picker; b.FlatStyle = FlatStyle.Flat; }
            storPrepare.Click += (s, e) => RunStorage("prepare", Loc.T("Prepare Windows to survive turning Intel VMD off?\r\n\r\nThis makes a restore point, pauses BitLocker, sets the standard AHCI and NVMe drivers to start at boot and arranges one Safe Mode start. Save your BitLocker recovery key first. Nothing is erased, and Undo puts every value back."));
            storFinish.Click += (s, e) => RunStorage("finish", null);
            storUndo.Click += (s, e) => RunStorage("undo", Loc.T("Put every value Prepare changed back?"));
            guide.ScriptErrorsSuppressed = true;
            ocLink.Text = Loc.T("OpenCore Install Guide (dortania.github.io/OpenCore-Install-Guide)"); ocLink.AutoSize = true;
            ocLink.LinkColor = Theme.Cyan; ocLink.Font = Theme.Link;
            ocLink.LinkClicked += (s, e) => System.Diagnostics.Process.Start("https://dortania.github.io/OpenCore-Install-Guide/");
            logLink.Text = Loc.T("Something went wrong? Scan for logs and send them"); logLink.AutoSize = true;
            logLink.LinkColor = Theme.Cyan; logLink.Font = Theme.Link;
            logLink.LinkClicked += (s, e) => OfferStickLogs(true);
            coffeeLink.Text = Loc.T("Buy me a coffee"); coffeeLink.AutoSize = true;
            coffeeLink.LinkColor = Theme.Cyan; coffeeLink.Font = Theme.Link;
            coffeeLink.LinkClicked += (s, e) => System.Diagnostics.Process.Start("https://buymeacoffee.com/nullmoth");
            // Every project 1401 is built on or downloads, with its author and licence (NOTICE.md in the package).
            creditsLink.Text = Loc.T("Credits"); creditsLink.AutoSize = true;
            creditsLink.LinkColor = Theme.Cyan; creditsLink.Font = Theme.Link;
            creditsLink.LinkClicked += (s, e) =>
            {
                var notice = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "engine", "app", "NOTICE.md");
                if (File.Exists(notice)) System.Diagnostics.Process.Start("notepad.exe", "\"" + notice + "\"");
                else System.Diagnostics.Process.Start("https://github.com/nullmoth/1401/blob/main/NOTICE.md");
            };
            drvLink.Text = Loc.T("Update the NVIDIA driver (newest release, here and on your 1401 stick)"); drvLink.AutoSize = true;
            drvLink.LinkColor = Theme.Cyan; drvLink.Font = Theme.Link;
            drvLink.LinkClicked += (s, e) => UpdateDriver();
            appLink.Text = Loc.T("Update 1401 (this app)"); appLink.AutoSize = true;
            appLink.LinkColor = Theme.Cyan; appLink.Font = Theme.Link;
            appLink.LinkClicked += (s, e) => UpdateApp();
            doctorLink.Text = Loc.T("Built your own EFI? Check it (and fix it) with the same rules 1401 uses"); doctorLink.AutoSize = true;
            doctorLink.LinkColor = Theme.Cyan; doctorLink.Font = Theme.Link;
            doctorLink.LinkClicked += (s, e) => CheckOwnEfi();
            firmwareLink.Text = Loc.T("Review firmware prerequisites"); firmwareLink.AutoSize = true;
            firmwareLink.LinkColor = Theme.Cyan; firmwareLink.Font = Theme.Link;
            firmwareLink.LinkClicked += (s, e) => {
                if (busy || firmwareGuideFile == null || !File.Exists(firmwareGuideFile)) return;
                prerequisiteReturnPage = page; showingPrerequisites = true; Go(3);
            };
            body.Controls.AddRange(new Control[] { title, note, facts, bar, log, disks, refresh, saveZip, osPick, expDrivers, persistNvram, externalTarget, newIdentity, utbPick, recoveryPick, storPrepare, storFinish, storUndo, guide, ocLink, logLink, coffeeLink, creditsLink, drvLink, appLink, doctorLink, firmwareLink, armApps, fullInstaller, goldenGate });

            Controls.Add(body); Controls.Add(nav); Controls.Add(foot); Controls.Add(head);
            // The stars drift: ten frames a second repaint the glass panels and the see-through text on them, never the
            // list, log or web view (those are opaque and would only flicker).
            sky.Tick += (o, e) =>
            {
                foreach (var pane in new Control[] { head, nav, foot }) pane.Invalidate(true);
                body.Invalidate(false);
                foreach (Control c in body.Controls) if (c.Visible && c.BackColor == Color.Transparent) c.Invalidate();
            };
            sky.Start();
            FormClosed += (o, e) => sky.Stop();
            body.Resize += (s, e) => LayoutBody();
            foot.Resize += (s, e) => LayoutFooter();
            DpiChanged += (s, e) => { FitToWorkingArea(e.DeviceDpiNew); LayoutBody(); LayoutFooter(); };
            ResumeLayout(false); PerformLayout();
            Go(0);
        }

    }
}
