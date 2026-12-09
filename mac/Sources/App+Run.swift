// 1401
// Copyright (c) 2026 NullMoth Systems. SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

import Cocoa
import CryptoKit
import IOKit
import Metal
import WebKit
import UniformTypeIdentifiers

extension App {
    /// Local AI on macOS 27, opt-in: Hackintosh-cuda by GeekAudio (llama.cpp through CUDA on the NVIDIA driver), carried
    /// in the kit's driver package. A yes passes --local-ai to setup; the kit's driver installer only stages it in
    /// /Library/NullMoth/ai, and the user installs it for their account on macOS 27 after the restart. Nothing is
    /// downloaded for it here.
    func askLocalAI() -> Bool {
        // Only asked when the machine has a card the macOS 27 NVIDIA driver runs (the same list Golden Gate's card_supported
        // reads, nvidia_gsp_ids.json: Turing through Blackwell). Any other NVIDIA device (an older card, a card's HDMI audio
        // function) gets no NVIDIA package on macOS 27, so Local AI would only be left out after the user said yes.
        guard let ids = table["ids"] as? [String: Any],
              pciIds().contains(where: { $0.vendor == 0x10de && ids[String(format: "%04X", $0.device)] != nil }) else { return false }
        let a = NSAlert()
        a.messageText = L10n.text("Also set up Local AI on macOS 27?")
        a.informativeText = L10n.text("Local AI runs language models such as Qwen3-8B on this PC's NVIDIA graphics card, with Hackintosh-cuda by GeekAudio (llama.cpp running on the NullMoth driver). It comes with the macOS 27 support files, so nothing more is downloaded now. Liberator places it in /Library/NullMoth/ai. After macOS 27 starts with the driver, open Terminal and run /Library/NullMoth/ai/ai_install.sh to install it for your account; it runs a short graphics test. The models are downloaded separately. It needs an NVIDIA card that the driver runs.")
        a.addButton(withTitle: L10n.text("Set up Local AI")); a.addButton(withTitle: L10n.text("Not now"))
        return a.runModal() == .alertFirstButtonReturn
    }
    /// The experimental Maxwell/Pascal (GTX 900/1000) driver for macOS 27 is used only when the user asks for it
    /// (nullmoth-golden-gate.sh --legacy-nvidia). Asked only on a machine whose NVIDIA cards are all Maxwell or Pascal:
    /// a card the regular driver runs is never moved to the experimental one.
    func askLegacyNvidia() -> Bool {
        let ids = table["ids"] as? [String: Any] ?? [:]
        let nvidia = pciIds().filter { $0.vendor == 0x10de && $0.device >= 0x1340 && $0.device <= 0x1d7f }
        guard !nvidia.isEmpty, !pciIds().contains(where: { $0.vendor == 0x10de && ids[String(format: "%04X", $0.device)] != nil }) else { return false }
        let a = NSAlert()
        a.messageText = L10n.text("Use the experimental driver for this GTX 900 or 1000 card on macOS 27?")
        a.informativeText = L10n.text("It is a test driver: it may not start, and macOS 27 then runs on the basic display. Without it, macOS 27 also runs on the basic display. You can start your current macOS from the boot picker either way.")
        a.addButton(withTitle: L10n.text("Not now")); a.addButton(withTitle: L10n.text("Use the test driver"))
        return a.runModal() == .alertSecondButtonReturn
    }

    func run(mode: String, pkg: String, efi: String, extra: [String], expectedSha: String? = nil) {
        guard ["dry", "install", "remove", "usbmap", "verbose", "tahoe", "tahoecancel", "goldengate"].contains(mode),
              !runningSetup, pendingDownload == nil else { return }
        // The driver this app carries is for macOS 15 and 26; on 27 it never installs, whatever the page sent (OSGate).
        // With a v3 kit on this Mac an install on 27 is the kit's own, and setup is given the kit instead of a package.
        // A Mac moved to macOS 27 by Golden Gate has no kit there yet; a build that pins one gets it in setup.
        let kit = GoldenGate.installKit(major: OSGate.currentMajor, kit: GoldenGate.kit(), kitState: App.goldenGateKitState())
        let kitInstall = OSGate.kitInstall(major: OSGate.currentMajor, kit: kit) && OSGate.kitModes.contains(mode)
        if let why = OSGate.refusal(mode: mode, major: OSGate.currentMajor, kit: kit) {
            send("run", ["state": "end", "mode": mode, "ok": false, "why": why]); return
        }
        runningSetup = true
        // Ask once, at install time, whether to send a single confirmation when this Mac first reaches its desktop
        // after the install (ReachedDesktop). Nothing today tells us whether an install actually booted through, so a
        // working Mac and a dead one both go quiet. It is opt-in and the default is not to send: only a real install,
        // and only if the user chooses Send, arms it, and it is armed below once the install has succeeded.
        var reachedDesktopConsent = false
        if mode == "install" {
            let a = NSAlert()
            a.messageText = L10n.text("Tell NullMoth this install worked?")
            a.informativeText = L10n.text("After this Mac restarts and reaches its desktop, Liberator can send one small confirmation to nullmothsystems.com - the macOS version, this Mac's model and CPU, the graphics cards, whether the display and the NVIDIA driver came up, and 1401's and OpenCore's versions - so a working install can be told apart from one that failed silently. It is sent once, then removes itself. Your name, your Mac's name, serial numbers and addresses are removed first. Nothing is sent unless you choose Send.")
            a.addButton(withTitle: L10n.text("Send once after it boots")); a.addButton(withTitle: L10n.text("Don't send"))
            reachedDesktopConsent = a.runModal() == .alertFirstButtonReturn
        }
        // Local AI is opt-in and only the kit's: asked for an install on macOS 27 (the one-button Golden Gate run asks too).
        let localAI = kitInstall && mode == "install" && askLocalAI()
        let log: URL
        do {
            let directory = try SavedReports.session(in: logs.appendingPathComponent("Reports"))
            // The version and time ride in the log itself: a sent log is otherwise unattributable once it is retained.
            let stamp = ISO8601DateFormatter().string(from: Date())
            let app = Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String ?? "?"
            log = try SavedReports.create(Data("Setup \(mode) started (1401 Mac \(app), driver \(Package.version), \(stamp)).\n".utf8), in: directory, name: "setup-\(mode).log")
        } catch {
            runningSetup = false
            send("run", ["state": "end", "mode": mode, "ok": false, "why": "Could not save a local report: \(error.localizedDescription)"])
            return
        }
        // macOS checks its Removable Volumes privacy setting against this app even for the root shell that runs setup, so
        // a USB stick's OpenCore config could not be opened there ("Code=257", seven Macs on 1.10 to 1.14.5, reported as
        // "no OpenCore config"). Opening it here first lets macOS ask the user in 1401's name before setup needs it.
        // Off the main thread and bounded: a stalled stick or a spun-down disk must not freeze the window (1.15 review).
        // Network volumes are skipped: OpenCore never starts from them, and an unreachable share would only add a wait.
        // Each read's outcome goes into the setup log: 2.7.2 setups still stopped on "not letting 1401 read"
        // after this read, and only this line can say whether the app's own read was refused too (permission refused
        // before, so the System Settings switch is the fix) or allowed while the setup's root shell was refused.
        let preread = DispatchGroup()
        let prereadLock = NSLock()
        var prereadLines: [String] = []
        DispatchQueue.global(qos: .userInitiated).async(group: preread) {
            for volume in FileManager.default.mountedVolumeURLs(includingResourceValuesForKeys: [.volumeIsInternalKey, .volumeIsLocalKey], options: [.skipHiddenVolumes]) ?? [] {
                let values = try? volume.resourceValues(forKeys: [.volumeIsInternalKey, .volumeIsLocalKey])
                if values?.volumeIsInternal == true || values?.volumeIsLocal == false { continue }
                for rel in ["EFI/OC/config.plist", "EFI/BOOT/config.plist"] {
                    let file = volume.appendingPathComponent(rel)
                    guard FileManager.default.fileExists(atPath: file.path) else { continue }
                    let fd = open(file.path, O_RDONLY)
                    var outcome: String
                    if fd < 0 { outcome = "refused (errno \(errno))" } else {
                        var byte: UInt8 = 0
                        outcome = read(fd, &byte, 1) == 1 ? "read ok" : "read failed (errno \(errno))"
                        close(fd)
                    }
                    prereadLock.lock(); prereadLines.append("NOTE app read of \(file.path): \(outcome)\n"); prereadLock.unlock()
                }
            }
        }
        let prereadDone = preread.wait(timeout: .now() + 3) == .success
        prereadLock.lock()
        var prereadText = prereadLines.joined()
        prereadLock.unlock()
        if !prereadDone { prereadText += "NOTE app read of removable volumes not finished within 3 s (a macOS permission question may be open)\n" }
        if prereadText.isEmpty { prereadText = "NOTE app read: no OpenCore config on a mounted removable volume\n" }
        SoftFail.value("append pre-read text to the log") { try SavedReports.append(Data(prereadText.utf8), to: log) }
        let res = Bundle.main.resourceURL!
        var args: [String]
        switch mode {
        case "remove": args = ["--remove"]
        case "usbmap", "verbose", "tahoecancel", "goldengate": args = extra
        case _ where kitInstall: args = OSGate.kitArguments(mode: mode, kit: kit) + (localAI ? ["--local-ai"] : [])
        default:
            args = ["--pkg", pkg, "--sha", expectedSha ?? Package.sha256, "--tool", res.appendingPathComponent("NullMothSafe.efi").path,
                    "--app", Bundle.main.executablePath ?? ""]
            if mode == "dry" { args.append("--dry") }
            // per-system rules: this machine's profile picks the rules (nullmoth-rules.json); their knobs go to the setup script
            let prof = App.machineProfile(pciDisplays())
            let sel = Profile.select(App.rules(), prof)
            for (k, v) in sel.conf.sorted(by: { $0.key < $1.key }) { args += ["--knob", "\(k)=\(v)"] }
            var record = prof; record["rules"] = sel.ids
            let pf = FileManager.default.temporaryDirectory.appendingPathComponent("nullmoth-profile-\(UUID().uuidString).json")
            if let d = try? JSONSerialization.data(withJSONObject: record, options: [.prettyPrinted, .sortedKeys]), (try? d.write(to: pf)) != nil {
                args += ["--profile", pf.path]
            }
            args += extra
        }
        if let cfg = ConfigChoice.path(efi) { args += ["--config", cfg] }
        else if efi != "auto", !efi.isEmpty, !efi.hasPrefix("config:") { args += ["--efi", efi] }
        let cmd = Privileged.bundleScript(res.appendingPathComponent("nullmoth-operation-capture.sh").path, args)
        send("run", ["state": "start", "mode": mode, "log": log.path])
        NSApp.activate(ignoringOtherApps: true)
        DispatchQueue.global().async {
            var captureFailed = false
            // osascript in its own process (Privileged.swift): WAS NSAppleScript on this background queue, where its
            // password panel could hang unseen and the window sat on "Finding the OpenCore partition"
            // A Golden Gate step may run for hours (the download). While it runs, the newest line of its step log is
            // shown beside the buttons; the whole output still arrives in the log below when the step ends.
            var limit: TimeInterval = 30 * 60
            var watch: DispatchSourceTimer?
            if mode == "goldengate" {
                limit = GoldenGate.timeLimit(step: extra.count > 1 ? extra[1] : "")
                var seen = ((try? FileManager.default.attributesOfItem(atPath: GoldenGate.stepLog))?[.size] as? Int) ?? 0
                var bar = GoldenGateProgress()
                let t = DispatchSource.makeTimerSource(queue: DispatchQueue.main)
                t.schedule(deadline: .now() + 2, repeating: 2)
                // the outer closure already holds self strongly, and the timer is cancelled when the step ends
                t.setEventHandler { [self] in
                    guard let d = FileManager.default.contents(atPath: GoldenGate.stepLog) else { return }
                    let r = GoldenGate.addedLines(of: String(decoding: d, as: UTF8.self), after: seen)
                    seen = r.seen
                    let now = Date().timeIntervalSince1970
                    for l in r.lines { bar.take(l, at: now) }
                    let newest = r.lines.last(where: { !$0.trimmingCharacters(in: .whitespaces).isEmpty && !$0.hasPrefix("RESULT ") && !GoldenGateProgress.isControl($0) }) ?? ""
                    if !newest.isEmpty { self.send("ggprogress", redact(String(newest.prefix(300)))) }
                    // The bar is sent on every look, not only when a line came: one stage moves by elapsed time.
                    if bar.active { let b = bar.show(at: now); self.send("ggbar", ["pct": b.percent, "text": L10n.progress(b.text)]) }
                }
                t.resume(); watch = t
            } else {
                // Users saw nothing while an install ran (up to 30 min) and could not tell it was working. The run's
                // lines come from the live copy the root side writes, every 2 s, whole lines only, redacted like the
                // log; a file older than this run (an earlier one's) is never shown. The full log replaces them at the end.
                let start = Date()
                var seen: UInt64 = 0
                var last = start
                let t = DispatchSource.makeTimerSource(queue: DispatchQueue.global())
                t.schedule(deadline: .now() + 2, repeating: 2)
                t.setEventHandler { [self] in
                    let now = Date()
                    let path = GoldenGate.setupLive
                    if let a = try? FileManager.default.attributesOfItem(atPath: path),
                       let m = a[.modificationDate] as? Date, m >= start.addingTimeInterval(-1),
                       let size = (a[.size] as? NSNumber)?.uint64Value, let h = FileHandle(forReadingAtPath: path) {
                        if size < seen { seen = 0 }      // the run truncated the file after the first look
                        if size > seen, (try? h.seek(toOffset: seen)) != nil, let d = try? h.read(upToCount: Int(min(size - seen, 1 << 20))),
                           let cut = d.lastIndex(of: 0x0A) {
                            let whole = d[d.startIndex..<cut]
                            seen += UInt64(whole.count + 1)
                            let lines = String(decoding: whole, as: UTF8.self).split(separator: "\n", omittingEmptySubsequences: false)
                                .map { redact(String($0)) }.filter { !$0.hasPrefix("RESULT ") }
                            if !lines.isEmpty { self.send("live", lines); last = now }
                        }
                        try? h.close()
                    }
                    self.send("livestat", ["secs": Int(now.timeIntervalSince(start)), "quiet": Int(now.timeIntervalSince(last))])
                }
                t.resume(); watch = t
            }
            let run = Privileged.run(cmd, timeout: limit)
            watch?.cancel()
            let err = run.error
            if !run.cancelled {
                do {
                    let directory = log.deletingLastPathComponent()
                    let warnings = try SavedReports.importCollection(run.output, to: directory)
                    for name in ["setup-output.txt", "setup-output-head.txt", "setup-output-tail.txt"] {
                        let file = directory.appendingPathComponent(name)
                        if FileManager.default.fileExists(atPath: file.path) {
                            try SavedReports.append(Data(contentsOf: file), to: log)
                        }
                    }
                    for warning in warnings { try SavedReports.append(Data(("\n" + warning + "\n").utf8), to: log) }
                    captureFailed = !warnings.isEmpty
                } catch {
                    captureFailed = true
                    let message = "Could not retain setup output: \(error.localizedDescription)"
                    do { _ = try SavedReports.create(Data(message.utf8), in: log.deletingLastPathComponent(), name: "setup-capture-error.txt") }
                    catch { self.send("lines", ["The capture error could not be saved: \(error.localizedDescription)"]) }
                    self.send("lines", [message])
                }
            } else {
                captureFailed = true
            }
            if mode != "goldengate" { self.send("liveclear", true) }   // the full log below replaces the live lines
            _ = self.flush(log, from: 0)
            let cancelled = run.cancelled
            if let error = err {
                let message = redact(error)
                do { _ = try SavedReports.create(Data(message.utf8), in: log.deletingLastPathComponent(), name: "setup-launch-error.txt") }
                catch { DispatchQueue.main.async { self.send("lines", ["Could not save the setup error: \(error.localizedDescription)"]) } }
            }
            let text = (try? String(contentsOf: log, encoding: .utf8)) ?? ""
            let result = text.split(separator: "\n").last(where: { $0.hasPrefix("RESULT ") })
            let succeeded = err == nil && !captureFailed && result == "RESULT ok"
            // Arm the one-time "reached the desktop" confirmation only when a real install succeeded and the user
            // agreed above; it fires at the next login and then removes itself. A declined install leaves nothing.
            if mode == "install" { ReachedDesktop.arm(consent: succeeded && reachedDesktopConsent) }
            DispatchQueue.main.async {
                self.runningSetup = false
                if cancelled { self.send("run", ["state": "cancelled", "mode": mode]) }
                else { self.send("run", ["state": "end", "mode": mode, "ok": succeeded, "log": log.path]) }
                // Nothing an install replaces is deleted: the scripts move what was in place to a backup folder and
                // print a BACKUP line naming it. The user is told where, once, when the run ends.
                let kept = text.split(separator: "\n").compactMap { line -> String? in
                    guard let r = line.range(of: "BACKUP ") else { return nil }
                    return String(line[r.upperBound...]).trimmingCharacters(in: .whitespaces)
                }
                if !cancelled && !kept.isEmpty {
                    let a = NSAlert()
                    a.messageText = L10n.text("Your previous files are kept")
                    a.informativeText = L10n.text("Nothing this update replaced was deleted. If anything does not work as before, these copies are what was in place:\n\n") + kept.map { "• " + $0 }.joined(separator: "\n")
                    a.addButton(withTitle: L10n.text("OK"))
                    a.runModal()
                }
            }
        }
    }
    func flush(_ log: URL, from: Int) -> Int {
        guard let t = try? String(contentsOf: log, encoding: .utf8) else { return from }
        let lines = t.split(separator: "\n", omittingEmptySubsequences: false).dropLast()
        // The lines that drive the Golden Gate bar are not text for the log on the page.
        if lines.count > from { send("lines", Array(lines[from...]).map(String.init).filter { !GoldenGateProgress.isControl($0) }) }
        return max(from, lines.count)
    }
}
