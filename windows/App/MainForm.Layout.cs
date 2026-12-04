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
        void FitToWorkingArea(int dpi = 0)
        {
            if (!IsHandleCreated || IsDisposed) return;
            var work = Screen.FromControl(this).WorkingArea;
            float dpiScale = (dpi > 0 ? dpi : (int)CurrentAutoScaleDimensions.Width) / 96F;
            int margin = Math.Max(24, (int)Math.Round(24F * dpiScale));
            int chromeWidth = Math.Max(0, Width - ClientSize.Width);
            int chromeHeight = Math.Max(0, Height - ClientSize.Height);
            int availableOuterWidth = Math.Max(320, work.Width - margin);
            int availableOuterHeight = Math.Max(260, work.Height - margin);
            int availableClientWidth = Math.Max(320, availableOuterWidth - chromeWidth);
            int availableClientHeight = Math.Max(260, availableOuterHeight - chromeHeight);
            int minWidth = Math.Min((int)Math.Round(640F * dpiScale), availableOuterWidth);
            int minHeight = Math.Min((int)Math.Round(420F * dpiScale), availableOuterHeight);
            MinimumSize = new Size(minWidth, minHeight);
            int width = Math.Min(ClientSize.Width, availableClientWidth);
            int height = Math.Min(ClientSize.Height, availableClientHeight);
            if (width != ClientSize.Width || height != ClientSize.Height) ClientSize = new Size(width, height);
        }

        void LayoutFooter()
        {
            if (foot.IsDisposed) return;
            const int gap = 10, right = 20;
            next.Top = 12;
            next.Left = Math.Max(gap, foot.ClientSize.Width - right - next.Width);
            back.Top = 12;
            back.Left = Math.Max(gap, next.Left - gap - back.Width);
        }

        void LayoutFactsColumns(int width)
        {
            if (facts.Columns.Count < 2) return;
            int available = Math.Max(240, width - SystemInformation.VerticalScrollBarWidth);
            int first = Math.Min(Math.Max(150, available / 3), Math.Max(150, available - 180));
            facts.Columns[0].Width = first;
            facts.Columns[1].Width = Math.Max(120, available - first - 4);
        }

        void LayoutLink(LinkLabel link, int left, int top, int width, ref int cursor)
        {
            if (!link.Visible) return;
            link.AutoSize = false;
            link.MaximumSize = new Size(width, 0);
            var preferred = link.GetPreferredSize(new Size(width, 0));
            link.SetBounds(left, top, width, Math.Max(24, preferred.Height));
            cursor = link.Bottom + 8;
        }

        // Short links share a line while they fit and wrap onto the next one when the window or the font does not allow it.
        void LayoutLinkRow(int left, int width, ref int cursor, params LinkLabel[] links)
        {
            int x = left, top = cursor, rowBottom = cursor;
            foreach (var link in links)
            {
                if (!link.Visible) continue;
                link.AutoSize = true;
                link.MaximumSize = new Size(width, 0);
                var size = link.GetPreferredSize(new Size(width, 0));
                if (x > left && x + size.Width > left + width) { x = left; top = rowBottom + 8; }
                link.SetBounds(x, top, size.Width, Math.Max(24, size.Height));
                x = link.Right + 24;
                rowBottom = Math.Max(rowBottom, link.Bottom);
            }
            if (rowBottom > cursor) cursor = rowBottom + 8;
        }
        int LinkRowHeight(int width, params LinkLabel[] links)
        {
            int x = 0, height = 0, row = 0;
            foreach (var link in links)
            {
                if (!link.Visible) continue;
                link.AutoSize = true;
                link.MaximumSize = new Size(width, 0);
                var size = link.GetPreferredSize(new Size(width, 0));
                if (x > 0 && x + size.Width > width) { height += row + 8; x = 0; row = 0; }
                x += size.Width + 24;
                row = Math.Max(row, Math.Max(24, size.Height));
            }
            return row > 0 ? height + row + 8 : 0;
        }
        int LinkHeight(LinkLabel link, int width)
        {
            if (!link.Visible) return 0;
            link.AutoSize = true;
            link.MaximumSize = new Size(width, 0);
            return Math.Max(24, link.GetPreferredSize(new Size(width, 0)).Height) + 8;
        }

        void LayoutBody()
        {
            if (body.IsDisposed || body.ClientSize.Width <= 0) return;
            int left = body.Padding.Left;
            int width = Math.Max(240, body.ClientSize.Width - body.Padding.Left - body.Padding.Right);
            int cursor = body.Padding.Top;
            int titleHeight = Math.Max(36, title.PreferredHeight);
            title.SetBounds(left, cursor, width, titleHeight);
            cursor = title.Bottom + 8;

            note.AutoSize = true;
            note.MinimumSize = new Size(width, 0);
            note.MaximumSize = new Size(width, 0);
            note.PerformLayout();
            var noteHeight = Math.Max(24, note.PreferredHeight);
            note.SetBounds(left, cursor, width, noteHeight);
            cursor = note.Bottom + 14;

            if (facts.Visible)
            {
                facts.SetBounds(left, cursor, width, Math.Max(96, facts.Height));
                LayoutFactsColumns(width);
                cursor = facts.Bottom + 12;
            }

            if (disks.Visible || refresh.Visible)
            {
                int refreshWidth = Math.Max(96, refresh.Width);
                int diskWidth = Math.Max(140, width - refreshWidth - 12);
                disks.SetBounds(left, cursor, diskWidth, Math.Max(28, disks.Height));
                refresh.SetBounds(left + diskWidth + 12, cursor - 2, refreshWidth, Math.Max(30, refresh.Height));
                saveZip.SetBounds(left + diskWidth + 12, refresh.Bottom + 6, refreshWidth, Math.Max(30, saveZip.Height));
                cursor = Math.Max(disks.Bottom, saveZip.Bottom) + 12;
            }

            if (armApps.Visible)
            {
                armApps.AutoSize = false;
                int armHeight = Math.Max(24, armApps.GetPreferredSize(new Size(width, 0)).Height);
                armApps.SetBounds(left, cursor, width, armHeight);
                cursor = armApps.Bottom + 12;
            }

            if (goldenGate.Visible)
            {
                goldenGate.SetBounds(left, cursor, Math.Min(width, 260), Math.Max(30, goldenGate.Height));
                cursor = goldenGate.Bottom + 12;
            }

            {
                int sx = left;
                foreach (var b in new[] { storPrepare, storFinish, storUndo })
                    if (b.Visible)
                    {
                        b.SetBounds(sx, cursor, b.PreferredSize.Width, Math.Max(30, b.PreferredSize.Height));
                        sx = b.Right + 10;
                    }
                if (storPrepare.Visible || storFinish.Visible || storUndo.Visible) cursor = Math.Max(storPrepare.Bottom, Math.Max(storFinish.Bottom, storUndo.Bottom)) + 12;
            }

            if (recoveryPick.Visible)
            {
                recoveryPick.SetBounds(left, cursor, Math.Min(width, Math.Max(300, recoveryPick.PreferredSize.Width)), Math.Max(30, recoveryPick.PreferredSize.Height));
                cursor = recoveryPick.Bottom + 12;
            }

            if (fullInstaller.Visible)
            {
                fullInstaller.AutoSize = false;
                int fiHeight = Math.Max(24, fullInstaller.GetPreferredSize(new Size(width, 0)).Height);
                fullInstaller.SetBounds(left, cursor, width, fiHeight);
                cursor = fullInstaller.Bottom + 12;
            }

            if (bar.Visible)
            {
                bar.SetBounds(left, cursor, width, Math.Max(18, bar.Height));
                cursor = bar.Bottom + 12;
            }

            if (osPick.Visible)
            {
                osPick.SetBounds(left, cursor, Math.Min(width, Math.Max(300, osPick.PreferredSize.Width)), osPick.Height);
                cursor = osPick.Bottom + 8;
            }

            if (expDrivers.Visible)
            {
                expDrivers.AutoSize = false;
                int boxHeight = Math.Max(24, expDrivers.GetPreferredSize(new Size(width, 0)).Height);
                expDrivers.SetBounds(left, cursor, width, boxHeight);
                cursor = expDrivers.Bottom + 12;
            }

            foreach (var opt in new[] { persistNvram, externalTarget, newIdentity })
                if (opt.Visible)
                {
                    opt.AutoSize = false;
                    opt.SetBounds(left, cursor, width, Math.Max(24, opt.GetPreferredSize(new Size(width, 0)).Height));
                    cursor = opt.Bottom + 8;
                }

            if (utbPick.Visible)
            {
                utbPick.SetBounds(left, cursor, Math.Min(width, Math.Max(300, utbPick.PreferredSize.Width)), Math.Max(30, utbPick.PreferredSize.Height));
                cursor = utbPick.Bottom + 12;
            }

            int linksReserve = LinkHeight(ocLink, width) + LinkRowHeight(width, logLink, coffeeLink, creditsLink) +
                               LinkRowHeight(width, drvLink, appLink) + LinkHeight(doctorLink, width) +
                               LinkHeight(firmwareLink, width);

            if (guide.Visible)
            {
                guide.Left = left;
                guide.Top = cursor;
                guide.Width = width;
                guide.Height = Math.Max(180, body.ClientSize.Height - cursor - body.Padding.Bottom);
                body.AutoScrollMinSize = new Size(0, guide.Bottom + body.Padding.Bottom);
                return;
            }

            if (log.Visible)
            {
                log.Left = left;
                log.Top = cursor;
                log.Width = width;
                log.Height = Math.Max(120, body.ClientSize.Height - cursor - body.Padding.Bottom - linksReserve);
                cursor = log.Bottom + 12;
            }

            LayoutLink(ocLink, left, cursor, width, ref cursor);
            LayoutLinkRow(left, width, ref cursor, logLink, coffeeLink, creditsLink);
            LayoutLinkRow(left, width, ref cursor, drvLink, appLink);
            LayoutLink(doctorLink, left, cursor, width, ref cursor);
            LayoutLink(firmwareLink, left, cursor, width, ref cursor);
            body.AutoScrollMinSize = new Size(0, cursor + body.Padding.Bottom);
        }
    }
}
