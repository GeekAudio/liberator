// 1401
// Copyright (c) 2026 NullMoth Systems. SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

import Cocoa
import CryptoKit
import IOKit
import Metal
import WebKit
import UniformTypeIdentifiers

extension App {
    func optionalDiagnostics() {
        guard let resources = Bundle.main.resourceURL else { return }
        send("diagnosticsStatus", ["text": "Checking availability. No trace starts."])
        DispatchQueue.global().async {
            let receipt = OptionalDiagnostics.prerequisites(executable: resources.appendingPathComponent("nullmoth-diagnostics-preflight"), targetPID: getpid())
            self.send("diagnosticsStatus", ["text": OptionalDiagnostics.guidance(receipt).components(separatedBy: "\n\n").map(L10n.text).joined(separator: "\n\n")])
        }
    }

    func importDiagnosticReceipt() {
        let panel = NSOpenPanel(); panel.title = L10n.text("Choose a saved diagnostics receipt")
        panel.allowsMultipleSelection = false; panel.canChooseDirectories = false
        panel.allowedContentTypes = [.json]
        guard panel.runModal() == .OK, let url = panel.url else { return }
        do {
            let data = try DiagnosticReceipts.privateFile(url)
            _ = try DiagnosticReceipts.validatedSummary(data)
            try FileManager.default.createDirectory(at: support, withIntermediateDirectories: true)
            try DiagnosticReceipts.stage(data, directory: support.appendingPathComponent("Diagnostics", isDirectory: true))
            send("diagnosticReceipt", ["text": "Saved receipt accepted. Only its validated count/configuration summary can be sent, after the separate Send logs confirmation. Nothing has been uploaded."])
        } catch {
            send("diagnosticReceipt", ["text": "Receipt refused. Choose an unchanged supported JSON receipt saved with this session's upload permission, owned by this account, with private file permissions (0600). Other logs remain available."])
        }
    }

    // "Clear old reports": the reports saved on this Mac go, every current log counts as handled (nothing written
    // before now is sent again), nullmothsystems.com deletes every report this install sent, and a new reporter token
    // starts. The token changes only when the server confirmed: a new one would leave the old reports out of reach.
    func clearReports() {
        let a = NSAlert()
        a.messageText = L10n.text("Clear old reports?")
        a.informativeText = L10n.text("Liberator deletes the reports saved on this Mac, asks nullmothsystems.com to delete every report this Mac sent, and from now on Send logs sends only what is written after this. Your own logs in Library/Logs/NullMoth stay.")
        a.addButton(withTitle: L10n.text("Clear")); a.addButton(withTitle: L10n.text("Cancel"))
        guard a.runModal() == .alertFirstButtonReturn else { send("reportsCleared", ["ok": false, "why": "Nothing was cleared."]); return }
        DispatchQueue.global().async {
            let fm = FileManager.default
            var removed = 0
            for s in (try? fm.contentsOfDirectory(at: logs.appendingPathComponent("Reports"), includingPropertiesForKeys: nil)) ?? [] {
                if (try? fm.removeItem(at: s)) != nil { removed += 1 }
            }
            ReportFreshness.markAllHandled(in: logs)
            let server = ReportFreshness.forgetOnServer(token: ReportFreshness.token())
            if server != nil { ReportFreshness.rotateToken() }
            DispatchQueue.main.async { self.send("reportsCleared", ["ok": true, "local": removed, "server": server ?? -1]) }
        }
    }

    // "Send logs" (two clicks: the button, then Send). Collects 1401's own logs, the driver's state, a redacted crash
    // report when the driver crashed, and - after macOS asks for the password - OpenCore's boot logs and saved panics
    // from every OpenCore partition (sticks included). Every file is uploaded with its SHA-256, and the site refuses
    // any upload whose bytes differ from it.
    // sample: "" = the ordinary logs; "flicker" = first 20 s of display timing taken while the screen flickers.
    // It rides the same collector, consent and upload as Send logs.
    func sendLogs(sample: String = "") {
        guard ["", "flicker"].contains(sample) else { return }
        let a = NSAlert()
        a.messageText = sample == "flicker" ? L10n.text("Record the flicker and send it to NullMoth") : L10n.text("Send logs to NullMoth")
        a.informativeText = L10n.text("Liberator sends a diagnostic report to nullmothsystems.com to help investigate this Mac. It includes updated NullMoth logs, driver state, update diagnostics, OpenCore startup logs, device and driver information, ACPI tables, system errors, and crash, hang and panic reports from the last 14 days. When available, it also includes logs and panics from the last macOS 27 startup. A separately imported diagnostics receipt is included only if that session allowed upload, and only as a validated count and configuration summary. The hardware map shows what the kernel detects. Before sending, Liberator removes personal identifiers including account and personal names it finds, Wi-Fi network names, email addresses, serial numbers and device addresses. macOS asks for your password to read system and startup logs.")
        if sample == "flicker" {
            a.informativeText = L10n.text("Start this while the screen is flickering. For 20 seconds Liberator records how the driver puts frames on the display (flip counts and timing, refused updates, the refresh rate and WindowServer's load), then sends it with the ordinary logs. Keep using the Mac normally while it records.\n\n") + a.informativeText
        }
        a.addButton(withTitle: L10n.text("Send")); a.addButton(withTitle: L10n.text("Cancel"))
        guard a.runModal() == .alertFirstButtonReturn else { send("logsDone", ["ok": false, "why": "Not sent."]); return }
        DispatchQueue.global().async {
            let fm = FileManager.default
            let dir: URL
            do {
                dir = try SavedReports.session(in: logs.appendingPathComponent("Reports"))
                _ = try SavedReports.create(Data("Log collection started. Files are retained locally after upload.\n".utf8), in: dir, name: "session.txt")
            } catch {
                DispatchQueue.main.async { self.send("logsDone", ["ok": false, "why": "Could not save a local report: \(error.localizedDescription)"]) }
                return
            }
            let script = Bundle.main.resourceURL!.appendingPathComponent("nullmoth-log-capture.sh").path
            let cmd = Privileged.bundleScript(script, [], env: sample.isEmpty ? "" : "NULLMOTH_SAMPLE=\(sample) ")
            var collectionErrors: [String] = []
            DispatchQueue.main.async {
                self.send("logsStatus", ["text": "Waiting for your Mac password (a macOS window asks for it). Collecting takes a few minutes; Liberator keeps working."])
                NSApp.activate(ignoringOtherApps: true)
            }
            // off the main thread: the app stays responsive while the logs are collected (Privileged.swift)
            // the password prompt is over once root has started the collector: say so, or the page keeps saying "Waiting
            // for your Mac password" through the whole collection and it looks stuck
            let run = Privileged.run(cmd, timeout: 15 * 60, started: {
                DispatchQueue.main.async { self.send("logsStatus", ["text": "Collecting logs. This takes a few minutes; 1401 keeps working."]) }
            })
            if run.cancelled {
                DispatchQueue.main.async { self.send("logsDone", ["ok": false, "why": "Not sent: the password prompt was cancelled."]) }
                return
            }
            DispatchQueue.main.async { self.send("logsStatus", ["text": "Sending..."]) }
            do { collectionErrors += try SavedReports.importCollection(run.output, to: dir) }
            catch { collectionErrors.append("System log collection was incomplete: \(error.localizedDescription)") }
            let err = run.error
            if let error = err { collectionErrors.append(redact(error)) }
            if !collectionErrors.isEmpty {
                do { _ = try SavedReports.create(Data(collectionErrors.joined(separator: "\n").utf8), in: dir, name: "collection-errors.txt") }
                catch { collectionErrors.append("The collector error summary could not be saved.") }
            }
            if let executable = Bundle.main.executableURL {
                let map = HardwareMapWorker.run(executable: executable)
                let target = dir.appendingPathComponent("hardware-map.json")
                do {
                    let data = try JSONSerialization.data(withJSONObject: map, options: [.prettyPrinted, .sortedKeys])
                    try data.write(to: target, options: .atomic)
                    try fm.setAttributes([.posixPermissions: 0o600], ofItemAtPath: target.path)
                } catch {
                    // the summary above is already written: this goes to the later error list and to a file of its own
                    let why = "The hardware map could not be saved: \(error.localizedDescription)"
                    collectionErrors.append(why)
                    SoftFail.value("write hardware-map-error.txt") { try SavedReports.create(Data((why + "\n").utf8), in: dir, name: "hardware-map-error.txt") }
                }
            }
            var files = ((try? fm.contentsOfDirectory(at: dir, includingPropertiesForKeys: nil)) ?? [])
            let sessions = (try? fm.contentsOfDirectory(at: logs.appendingPathComponent("Reports"), includingPropertiesForKeys: [.contentModificationDateKey])) ?? []
            // Setup logs written before this app was built came from an older setup script. 1.11 sent 1.10's
            // "AMFIPass.kext is not in this OpenCore EFI" stops under a 1.11 label (13 uploads), beside the
            // newer run that had already fixed it. Pending files are kept: they are uploads that have not gone out yet.
            // Only what is new goes up (ReportFreshness): an earlier send's unsent copies are dropped, because this
            // collection replaces them, and a log in ~/Library/Logs/NullMoth goes only when it changed since its last
            // confirmed send (whole, as a snapshot: the server keeps only the newest send). Before, every send repeated
            // every earlier one.
            for session in sessions where session != dir {
                for f in (try? fm.contentsOfDirectory(at: session, includingPropertiesForKeys: nil)) ?? []
                where f.lastPathComponent.hasPrefix("pending-") { SoftFail.value("remove an earlier send's pending file") { try fm.removeItem(at: f) } }
            }
            let pendingFiles: [URL] = []
            let fresh = ReportFreshness.freshLogs(in: logs, copyInto: dir)
            // the 24 most recently written logs, by the log's own date (the snapshot copies are all new)
            func written(_ i: ReportFreshness.Item) -> Date {
                (try? URL(fileURLWithPath: i.log).resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate) ?? .distantPast
            }
            files += fresh.items.sorted { written($0) < written($1) }.suffix(24).map(\.send)
            // the ARM translator's own logs (~/Library/Logs/NullMoth/arm), newest first, as copies in this report so the
            // queue redacts and uploads them like every other file
            files += self.armLogCopies(into: dir)
            for crash in userApplicationCrashes() {
                let target = dir.appendingPathComponent("macos-" + crash.lastPathComponent)
                if (try? fm.copyItem(at: crash, to: target)) != nil { files.append(target) }
            }
            let crashes = driverCrashes(sinceInstallOnly: false)
            if !crashes.isEmpty {
                let cr = dir.appendingPathComponent("crash-report.txt")
                if writeReport(Array(crashes.prefix(3)), to: cr) { files.append(cr) }
            }
            var ids: [String] = [], errs: [String] = collectionErrors + fresh.missed.map { L10n.format("The log %@ could not be copied into this report.", $0) }
            let savedReceipt = support.appendingPathComponent("Diagnostics/diagnostic-receipt.json")
            if fm.fileExists(atPath: savedReceipt.path) {
                do {
                    let data = try DiagnosticReceipts.privateFile(savedReceipt)
                    let summary = try DiagnosticReceipts.sanitized(data, sendLogsConsent: true)
                    let target = dir.appendingPathComponent("diagnostic-session.json")
                    try summary.write(to: target, options: .atomic)
                    try fm.setAttributes([.posixPermissions: 0o600], ofItemAtPath: target.path)
                    files.append(target)
                } catch { errs.append("The optional diagnostics receipt was refused; ordinary logs are retained.") }
            }
            if err != nil { errs.append("Some system logs could not be collected. See collect.txt for details.") }
            // Directory enumeration is unordered: a stick with many boot logs could crowd out
            // the GPU state, kernel log, or crash report. Always send those first.
            let important = ["findings.txt", "display-flicker-sample.txt", "hardware-map.json", "probe-system.txt", "probe-devices.txt", "probe-kexts.txt", "probe-crashes.txt", "probe-macos27-errors.txt", "probe-errors-this-start.txt", "probe-errors-previous-starts.txt", "driver-state.txt", "driver-kernel-log.txt", "driver-display.txt", "previous-boot-kernel-log.txt", "macos27-kernel-log.txt", "display-trace.txt", "display-kernel.txt", "display-ws.txt", "gpu-all.txt", "driver-plugin-log.txt", "crash-report.txt", "driver-wsreset.log.txt", "diagnostic-session.json", "collect.txt", "driver-update-log.txt"]
            files.sort {
                let a = supportCrashRank($0.lastPathComponent) ?? (important.firstIndex(of: $0.lastPathComponent) ?? important.count)
                let b = supportCrashRank($1.lastPathComponent) ?? (important.firstIndex(of: $1.lastPathComponent) ?? important.count)
                let pendingA = $0.lastPathComponent.hasPrefix("pending-")
                let pendingB = $1.lastPathComponent.hasPrefix("pending-")
                if pendingA != pendingB { return pendingA }
                return a == b ? $0.lastPathComponent < $1.lastPathComponent : a < b
            }
            // One random value per send, shared by every file of it, so the site can group one run's logs. It names the
            // run, not the Mac: a new one each time.
            let batch = newUploadBatch()
            let notes = "1401 Mac \(Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String ?? "?") (driver \(Package.version)) logs (sent from the app)"
            let sent = uploadReports(files: files, pendingFiles: pendingFiles, in: dir, notes: notes, batch: batch)
            guard sent.queued else {
                DispatchQueue.main.async { self.send("logsDone", ["ok": false, "why": "Could not save the report queue: \(sent.errors.first ?? "")", "localPath": dir.path]) }
                return
            }
            ids = sent.ids; errs += sent.errors
            // a log's sent offset moves only when the server confirmed that log's own file
            ReportFreshness.recordConfirmed(fresh.items)
            DispatchQueue.main.async { self.send("logsDone", ["ok": !ids.isEmpty, "ids": ids, "errors": errs, "localPath": dir.path]) }
        }
    }

    /// Up to 8 of the newest ARM translator logs, copied as arm-<name>.txt; a big log keeps its last 3 MB, where the
    /// failure is.
    func armLogCopies(into dir: URL) -> [URL] {
        let fm = FileManager.default
        let date = { (u: URL) in (try? u.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate) ?? .distantPast }
        let found = ((try? fm.contentsOfDirectory(at: ArmApps.logDir, includingPropertiesForKeys: [.contentModificationDateKey, .isRegularFileKey])) ?? [])
            .filter { (try? $0.resourceValues(forKeys: [.isRegularFileKey]).isRegularFile) == true }
            .sorted { date($0) > date($1) }.prefix(8)
        var out: [URL] = []
        for f in found {
            guard let h = try? FileHandle(forReadingFrom: f) else { continue }
            defer { try? h.close() }
            let size = (try? h.seekToEnd()) ?? 0
            try? h.seek(toOffset: size > 3 << 20 ? size - (3 << 20) : 0)
            guard let data = try? h.readToEnd() else { continue }
            let target = dir.appendingPathComponent("arm-" + f.deletingPathExtension().lastPathComponent + ".txt")
            if (try? data.write(to: target, options: .atomic)) != nil {
                SoftFail.value("restrict collected log") { try fm.setAttributes([.posixPermissions: 0o600], ofItemAtPath: target.path) }; out.append(target)
            }
        }
        return out
    }

    func crashReportFromWindow() {
        let cr = driverCrashes(sinceInstallOnly: false)
        guard !cr.isEmpty else { send("crashDone", ["ok": false, "why": "No crash that names the driver was found."]); return }
        let f = DateFormatter(); f.dateFormat = "yyyy-MM-dd-HHmm"
        let dst = FileManager.default.urls(for: .desktopDirectory, in: .userDomainMask)[0].appendingPathComponent("1401-crash-\(f.string(from: Date())).txt")
        if writeReport(cr, to: dst) {
            NSWorkspace.shared.activateFileViewerSelecting([dst]); NSWorkspace.shared.open(uploadPage)
            send("crashDone", ["ok": true, "path": dst.path])
        } else { send("crashDone", ["ok": false, "why": "Could not write the report to the Desktop."]) }
    }
}
