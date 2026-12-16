// 1401
// Copyright (c) 2026 NullMoth Systems. SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

import Cocoa
import CryptoKit
import IOKit
import Metal
import WebKit
import UniformTypeIdentifiers

let uploadPage = URL(string: "https://nullmothsystems.com/#send")!
let support = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0].appendingPathComponent("NullMoth")
let logs = FileManager.default.urls(for: .libraryDirectory, in: .userDomainMask)[0].appendingPathComponent("Logs/NullMoth")

func sha256(_ url: URL) -> String? {
    guard let h = try? FileHandle(forReadingFrom: url) else { return nil }
    defer { try? h.close() }
    var hasher = SHA256()
    while let d = try? h.read(upToCount: 1 << 20), !d.isEmpty { hasher.update(data: d) }
    return hasher.finalize().map { String(format: "%02x", $0) }.joined()
}
func json(_ o: Any) -> String {
    (try? JSONSerialization.data(withJSONObject: o, options: [.prettyPrinted, .sortedKeys])).map { String(decoding: $0, as: UTF8.self) } ?? "{}"
}

final class App: NSObject, NSApplicationDelegate, WKScriptMessageHandler, WKUIDelegate, URLSessionDownloadDelegate {
    var window: NSWindow!
    var web: WKWebView!
    var webLock: WebLock?
    var table: [String: Any] = [:]
    var seenUsb: [String: Set<String>] = [:]
    var usbTimer: Timer?
    var usbGeneration = 0

    func applicationDidFinishLaunching(_ n: Notification) {
        let res = Bundle.main.resourceURL!
        if let d = try? Data(contentsOf: res.appendingPathComponent("nvidia_gsp_ids.json")),
           let j = try? JSONSerialization.jsonObject(with: d) as? [String: Any] { table = j }
        let cfg = WKWebViewConfiguration()
        cfg.userContentController.add(self, name: "nm")
        cfg.userContentController.addUserScript(WKUserScript(
            source: L10n.webScript,
            injectionTime: .atDocumentStart, forMainFrameOnly: true))
        web = WKWebView(frame: .zero, configuration: cfg)
        web.uiDelegate = self
        webLock = WebLock(root: res); web.navigationDelegate = webLock   // only the bundled pages, see WebLock
        // The web view keeps its own background on. With it off, the window showed only the animated sky layers on
        // the NVIDIA driver (#646, RTX 2080, 3.0): a see-through web view's base layer was never put on screen, while
        // the same page in an opaque web view drew completely. The page paints its own background, so nothing
        // visible depends on the web view being see-through.
        // The page draws its own striped title bar under a transparent one, so the window's close, minimise and zoom
        // buttons sit on it; the strip below keeps the window draggable, since the web view takes every click.
        window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 1100, height: 760),
                          styleMask: [.titled, .closable, .miniaturizable, .resizable, .fullSizeContentView], backing: .buffered, defer: false)
        window.title = "Liberator ZH"; window.titlebarAppearsTransparent = true; window.titleVisibility = .hidden
        window.minSize = NSSize(width: 960, height: 620)
        window.backgroundColor = .black
        window.contentView = TitleBar.container(web: web, size: window.contentRect(forFrameRect: window.frame).size)
        window.center()
        window.makeKeyAndOrderFront(nil)
        web.loadFileURL(res.appendingPathComponent("index.html"), allowingReadAccessTo: res)
        NSApp.activate(ignoringOtherApps: true)
    }
    func applicationShouldTerminateAfterLastWindowClosed(_ s: NSApplication) -> Bool { true }

    func webView(_ w: WKWebView, runJavaScriptConfirmPanelWithMessage m: String, initiatedByFrame f: WKFrameInfo, completionHandler: @escaping (Bool) -> Void) {
        let a = NSAlert(); a.messageText = m; a.addButton(withTitle: L10n.text("OK")); a.addButton(withTitle: L10n.text("Cancel"))
        completionHandler(a.runModal() == .alertFirstButtonReturn)
    }

    func send(_ event: String, _ data: Any) {
        var payload = data
        let state = (data as? [String: Any])?["state"] as? String
        if (["dl", "upd"].contains(event) && ["start", "error"].contains(state ?? "")) || event == "usbErr" {
            do {
                let directory = try SavedReports.session(in: logs.appendingPathComponent("Reports"))
                let record: [String: Any] = ["event": event, "data": data,
                    "app_version": Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String ?? "unavailable",
                    "helper_version": Package.version, "helper_sha256": Package.sha256,
                    "os_version": ProcessInfo.processInfo.operatingSystemVersionString,
                    "time": ISO8601DateFormatter().string(from: Date())]
                _ = try SavedReports.create(Data(redact(json(record)).utf8), in: directory, name: "setup-" + event + ".txt")
            } catch {
                let warning = "The local operation report could not be saved: \(error.localizedDescription)"
                if var fields = data as? [String: Any] {
                    fields["why"] = ((fields["why"] as? String).map { $0 + " " } ?? "") + warning
                    payload = fields
                } else { payload = "\(data) \(warning)" }
            }
        }
        guard let j = try? JSONSerialization.data(withJSONObject: ["event": event, "data": payload]),
              let s = String(data: j, encoding: .utf8) else { return }
        DispatchQueue.main.async { self.web.evaluateJavaScript("NM.on(\(s))") }
    }

    func userContentController(_ c: WKUserContentController, didReceive m: WKScriptMessage) {
        guard webLock?.trusted(m) == true, let b = m.body as? [String: Any], let act = b["act"] as? String else { return }
        switch act {
        case "scan": DispatchQueue.global().async { self.send("scan", self.scan()) }
        case "download": download()
        case "checkUpdate": checkUpdate()
        case "updateDriver": updateDriver(efi: b["efi"] as? String ?? "auto")
        case "updateApp": updateApp()
        case "run":
            guard let mode = AppActions.directRunMode(b["mode"]) else { return }
            // install and dry runs use the package this app chose itself, never a path from the page (remove needs none)
            // On macOS 27 with a kit the install is the kit's own: setup is given the kit, never a package, so the
            // macOS 15/26 driver package is not looked for (a Mac moved to macOS 27 has none in its new Downloads).
            let kitRun = OSGate.kitModes.contains(mode) && OSGate.kitInstall(major: OSGate.currentMajor,
                kit: GoldenGate.installKit(major: OSGate.currentMajor, kit: GoldenGate.kit(), kitState: App.goldenGateKitState()))
            if mode == "remove" || kitRun { run(mode: mode, pkg: "", efi: b["efi"] as? String ?? "auto", extra: []) }
            else if let pkg = rootPackage() { run(mode: mode, pkg: pkg.path, efi: b["efi"] as? String ?? "auto", extra: [], expectedSha: pkg.sha) }
            else { send("run", ["state": "end", "mode": mode, "ok": false, "why": "The checked driver package was not found, or it does not match this app's pinned SHA-256: download it again."]) }
        case "restart": NSAppleScript(source: "tell application \"System Events\" to restart")?.executeAndReturnError(nil)
        case "privacy": NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.preference.security?Security")!)
        case "logs": SoftFail.value("create the logs folder") { try FileManager.default.createDirectory(at: logs, withIntermediateDirectories: true) }; NSWorkspace.shared.open(logs)
        case "open": if let u = b["url"] as? String, let url = URL(string: u), url.scheme == "https" { NSWorkspace.shared.open(url) }
        case "usbStart": usbWatch(true)
        case "usbStop": usbWatch(false)
        case "usbWrite": usbWrite(b["sel"] as? [String: [String: Int]] ?? [:], efi: b["efi"] as? String ?? "auto")
        case "crashReport": crashReportFromWindow()
        case "sendLogs": sendLogs(sample: b["sample"] as? String ?? "")
        case "clearReports": clearReports()
        case "gpumap": mapGPU()   // "Map my GPU" (experimental, opt-in)
        case "tccGrant": tccGrant()
        case "mountEfi": DispatchQueue.global().async { self.send("efiMount", EfiCheck.mount()) }
        case "checkEfi": let efi = b["efi"] as? String ?? "auto"; DispatchQueue.global().async { self.send("efiCheck", EfiCheck.run(efi: efi)) }
        case "optionalDiagnostics": optionalDiagnostics()
        case "importDiagnosticReceipt": importDiagnosticReceipt()
        case "verbose": run(mode: "verbose", pkg: "", efi: b["efi"] as? String ?? "auto", extra: ["--verbose", (b["on"] as? Bool ?? false) ? "on" : "off"])
        case "backlight": run(mode: "verbose", pkg: "", efi: b["efi"] as? String ?? "auto",
                              extra: ["--backlight", (b["on"] as? Bool ?? false) ? "on" : "off"])
        case "hidpi": run(mode: "verbose", pkg: "", efi: b["efi"] as? String ?? "auto",
                          extra: ["--hidpi", (b["on"] as? Bool ?? false) ? "on" : "off"])
        // the opt-in AMD/Intel GPU driver (setup --gpu-test); --tool tells setup where the firmware list sits
        // a Mac with no NVIDIA card has no driver install behind it: the checked package rides along so setup can take
        // the AMD/Intel test driver from it (setup verifies the SHA-256 again on a root-owned copy)
        case "tester":
            let on = b["on"] as? Bool ?? false
            if let why = Tester.set(on: on) { send("tester", ["ok": false, "why": why]) }
            else { send("tester", ["ok": true, "on": on]) }
        // early updates: with "on" it is the switch; without, the page is asking where the switch stands
        case "early":
            let saved = (b["on"] as? Bool).map { UpdateChannel.set(on: $0) } ?? true
            send("early", ["on": UpdateChannel.isOn, "saved": saved])
        // Intel Xe graphics through WhateverXe (setup --xe): setup downloads WhateverXe and its author's parts itself
        case "gm": gmAction(b)       // the Tools tab's Game Mode card (it had no handler: its buttons did nothing)
        case "xe": run(mode: "verbose", pkg: "", efi: b["efi"] as? String ?? "auto", extra: ["--xe", (b["on"] as? Bool ?? false) ? "on" : "off"])
        // AMD Radeon RX 9070 / 9070 XT through AMDRadeonRDNA4 (setup --rdna4): setup downloads the author's release itself
        case "rdna4": run(mode: "verbose", pkg: "", efi: b["efi"] as? String ?? "auto", extra: ["--rdna4", (b["on"] as? Bool ?? false) ? "on" : "off"])
        // macOS's code-signing checks back on, or off again (setup --code-signing on|off); setup checks the proof itself
        case "codesign": run(mode: "verbose", pkg: "", efi: b["efi"] as? String ?? "auto", extra: ["--code-signing", (b["on"] as? Bool ?? false) ? "on" : "off"])
        // older cards Apple dropped: AMD GCN 1-3, NVIDIA Kepler, Maxwell/Pascal, Intel HD 4000-Iris Pro 6200 (setup --gpukit kit:on|off)
        case "gpukit":
            guard let kit = b["kit"] as? String, ["amdgcn", "kepler", "legacyrm", "inteligpu"].contains(kit) else {
                send("run", ["state": "end", "mode": "verbose", "ok": false, "why": "That driver kit is not known; nothing was changed."]); break }
            run(mode: "verbose", pkg: "", efi: b["efi"] as? String ?? "auto", extra: ["--gpukit", kit + ":" + ((b["on"] as? Bool ?? false) ? "on" : "off")])
        // Motorcomm YT6801 Ethernet: the author's own DriverKit release, fetched from the author, opened for the user to approve
        case "yt6801":
            let op = b["op"] as? String ?? "check"
            DispatchQueue.global().async { self.yt6801(op) }
        // ForbiddenItlwm (AirDrop over Intel Wi-Fi) in place of AirportItlwm, opt-in (setup --itlwm): setup checks this Mac's macOS
        // version against the ones its author lists, downloads the release itself, and undoes it byte for byte with "off".
        case "itlwm": run(mode: "verbose", pkg: "", efi: b["efi"] as? String ?? "auto", extra: ["--itlwm", (b["on"] as? Bool ?? false) ? "on" : "off"])
        // hybrid laptops: the Intel panel driver (NMIntelFB) and the nmhybrid boot argument (setup --hybrid off|copy|import).
        // The checked driver package rides along so setup can take the kext from it (it verifies the SHA-256 again).
        // the user's own OpenCore config.plist, for a Mac whose startup partition cannot be confirmed (setup --config)
        case "pickconfig":
            let panel = NSOpenPanel()
            panel.title = L10n.text("Choose the OpenCore config.plist this Mac starts from")
            panel.canChooseFiles = true; panel.canChooseDirectories = false; panel.allowsMultipleSelection = false
            if panel.runModal() == .OK, let u = panel.url, ConfigChoice.path(u.path) != nil { send("configPicked", ["path": u.path]) }
        case "autologinoff": run(mode: "verbose", pkg: "", efi: "auto", extra: ["--autologin-off"])
        case "hybrid":
            let level = b["level"] as? String ?? "off", efi = b["efi"] as? String ?? "auto"
            guard ["off", "copy", "import"].contains(level) else { break }
            if level == "off" { run(mode: "verbose", pkg: "", efi: efi, extra: ["--hybrid", "off"]); break }
            guard let pkg = rootPackage() else {
                send("run", ["state": "end", "mode": "verbose", "ok": false, "why": "Hybrid laptop mode needs the checked driver package: download it first."]); break }
            run(mode: "verbose", pkg: "", efi: efi, extra: ["--hybrid", level, "--pkg", pkg.path, "--sha", pkg.sha])
        // Ryzen laptops: the power-limit profile (setup --ryzen-power on|off); the checked driver package rides along so setup can
        // take the NMSMN kext and the RyzenAdj build from it (it verifies the SHA-256 again). Off needs no package.
        // GPU boost (setup --gpu-boost on|off|remove): on takes the daemon from the checked package; status is read here, no password
        // Experimental features (setup --experimental <ids>): the page sends the whole list that should be on; unknown ids refuse it
        case "experimental":
            guard let list = Experimental.argument(b["items"]) else {
                send("run", ["state": "end", "mode": "verbose", "ok": false, "why": "That list of experimental features was not accepted; nothing was changed."]); break }
            run(mode: "verbose", pkg: "", efi: b["efi"] as? String ?? "auto", extra: ["--experimental", list])
        case "gpuboost":
            let op = b["op"] as? String ?? "status"
            if op == "status" { send("boostStatus", ["text": GPUBoost.describe(installed: GPUBoost.installed(), setting: GPUBoost.setting(), trusted: GPUBoost.installedProgram().map { GPUBoost.trusted($0) } ?? true)]); break }
            guard ["on", "off", "remove"].contains(op) else { break }
            if op != "on" { run(mode: "verbose", pkg: "", efi: b["efi"] as? String ?? "auto", extra: ["--gpu-boost", op]); break }
            guard let pkg = rootPackage() else {
                send("run", ["state": "end", "mode": "verbose", "ok": false, "why": "GPU boost needs the checked driver package: download it first."]); break }
            run(mode: "verbose", pkg: "", efi: b["efi"] as? String ?? "auto", extra: ["--gpu-boost", "on", "--pkg", pkg.path, "--sha", pkg.sha])
        case "ryzenpower":
            let efi = b["efi"] as? String ?? "auto"
            if b["status"] as? Bool ?? false { run(mode: "verbose", pkg: "", efi: efi, extra: ["--ryzen-power", "status"]); break }
            guard b["on"] as? Bool ?? false else { run(mode: "verbose", pkg: "", efi: efi, extra: ["--ryzen-power", "off"]); break }
            // the four limits from the page, checked here as well as in setup; setup only ever installs the pinned RyzenAdj build the package carries
            let n = { (k: String) in (b[k] as? NSNumber)?.intValue ?? -1 }
            let lim = RyzenPower.limits(stapm: n("stapm"), slow: n("slow"), fast: n("fast"), temp: n("temp"))
            guard let limits = lim.limits else {
                send("run", ["state": "end", "mode": "verbose", "ok": false, "why": lim.why ?? "The limits were not accepted."]); break }
            guard let pkg = rootPackage() else {
                send("run", ["state": "end", "mode": "verbose", "ok": false, "why": "The Ryzen power profile needs the checked driver package: download it first."]); break }
            run(mode: "verbose", pkg: "", efi: efi, extra: ["--ryzen-power", "on", "--ryzen-limits", limits, "--pkg", pkg.path, "--sha", pkg.sha])
        case "settings": if !SettingsPanel.show() { send("run", ["state": "end", "mode": "verbose", "ok": false, "why": "The settings list is missing from this copy of the app."]) }
        case "gputest":
            let on = b["on"] as? Bool ?? false, efi = b["efi"] as? String ?? "auto"
            let extra = ["--gpu-test", on ? "on" : "off", "--tool", Bundle.main.resourceURL!.appendingPathComponent("NullMothSafe.efi").path]
            guard on else { run(mode: "verbose", pkg: "", efi: efi, extra: extra); break }
            // turning it on takes the AMD/Intel driver's own package (downloaded once, checked against its pin)
            DispatchQueue.global().async {
                guard let path = self.gpuPackage() else { return }
                DispatchQueue.main.async { self.run(mode: "verbose", pkg: "", efi: efi, extra: extra + ["--pkg", path, "--sha", self.gpuPackageSha]) }
            }
        // macOS 15 -> 26: setup's one-button path ("--update prepare" with the package) installs or updates the driver,
        // then parks it and sets the installer's small BAR; "--update cancel" puts it all back before the update
        case "osupdate":
            if b["cancel"] as? Bool ?? false {
                run(mode: "tahoecancel", pkg: "", efi: b["efi"] as? String ?? "auto", extra: ["--update", "cancel"])
            } else if let pkg = rootPackage() {
                run(mode: "tahoe", pkg: pkg.path, efi: b["efi"] as? String ?? "auto", extra: ["--update", "prepare"], expectedSha: pkg.sha)
            } else {
                send("run", ["state": "end", "mode": "tahoe", "ok": false, "why": "The checked driver package was not found, or it does not match this app's pinned SHA-256: download it again."])
            }
        // ARM apps (opt-in): translating Apple silicon apps for this Mac (ArmApps.swift)
        case "arm": armAction(b)
        // macOS 26 -> 27 (v3 kit only): setup finds the startup partition and hands the step to nullmoth-golden-gate.sh
        case "goldengate":
            let step = b["step"] as? String ?? "", kit = GoldenGate.kit()
            if let why = GoldenGate.refusal(step: step, major: OSGate.currentMajor, kit: kit, kitState: App.goldenGateKitState()) {
                send("run", ["state": "end", "mode": "goldengate", "ok": false, "why": why]); break
            }
            var extra = ["--golden-gate", step]
            if step == "all" {
                // The one button: everything from the kit to the switch of startup files, in one run. The switch is
                // the only step that changes how this Mac starts, so the user is asked once, before anything runs.
                let a = NSAlert()
                a.messageText = L10n.text("Prepare this Mac for macOS 27 and start from its startup files?")
                a.informativeText = L10n.text("Liberator downloads what it needs (about 27 GB), puts macOS 27 on its own new volumes beside the macOS you use now, sets it up, and then makes the macOS 27 startup files the default. This takes a while. Your current macOS and its startup files are kept, and Cancel Golden Gate puts them back. Keep your 1401 USB stick.")
                // The page's default is to bring this account over; its tick box asks for a new Mac instead.
                let bring = b["bringAccount"] as? Bool == true
                a.informativeText += bring ? L10n.text("\n\nmacOS 27 will start with your account brought over.") : L10n.text("\n\nmacOS 27 will start at Apple's setup like a new Mac.")
                if let gb = GoldenGate.sizeArgs(b["sizeGB"]).last { a.informativeText += L10n.format("\n\nmacOS 27 may use up to %@ GB of this disk.", gb) }
                a.informativeText += "\n\n" + L10n.text("Leave FileVault off in macOS 27 Setup Assistant. This kit cannot start macOS 27 from a FileVault volume. You can enable FileVault in System Settings after confirming that macOS 27 starts.")
                a.addButton(withTitle: L10n.text("Cancel")); a.addButton(withTitle: L10n.text("Prepare for Golden Gate"))
                guard a.runModal() == .alertSecondButtonReturn else { send("run", ["state": "cancelled", "mode": "goldengate"]); break }
                extra.append("--confirm")
                if bring { extra += ["--bring-account", NSUserName()] }
                extra += GoldenGate.sizeArgs(b["sizeGB"])
                // macOS 27 is its own install with its own accounts: the one-time report armed in this account never
                // runs there, so a PC that starts macOS 27 perfectly and one that never reaches its desktop both go
                // quiet. It is opt-in and the default is not to send; with a yes, setup leaves the answer on the
                // macOS 27 volume and the kit's start reporter sends from there (bringup/start-report.sh in the kit).
                let r = NSAlert()
                r.messageText = L10n.text("Tell NullMoth how macOS 27 starts on this PC?")
                r.informativeText = L10n.text("After macOS 27 first reaches its desktop, it can send one small summary to nullmothsystems.com - the macOS version, this PC's model and processor, the graphics cards, whether the display and the driver came up, and how long the start took. If a start does not reach the desktop, the next start can send that start's own display and driver log lines, at most three times. Names, serial numbers and addresses are taken out. Nothing else is collected and nothing is sent later.")
                r.addButton(withTitle: L10n.text("Send")); r.addButton(withTitle: L10n.text("Don't send"))
                if r.runModal() == .alertFirstButtonReturn { extra.append("--report-consent") }
                // Local AI on macOS 27 (opt-in, the kit's driver package carries it): staged by the finish step on a yes.
                if askLocalAI() { extra.append("--local-ai") }
                if askLegacyNvidia() { extra.append("--gg-legacy-nvidia") }
                // An archive of this build's kit that is already in Downloads is used instead of downloading it again;
                // setup checks it against the pin either way.
                let name = GoldenGate.pinValue(App.goldenGatePin() ?? "", "name")
                let local = NSHomeDirectory() + "/Downloads/" + name
                if !name.isEmpty, App.goldenGateKitState() != "current", FileManager.default.fileExists(atPath: local) { extra += ["--v3-kit-file", local] }
                run(mode: "goldengate", pkg: "", efi: b["efi"] as? String ?? "auto", extra: extra); break
            }
            if step == "kit" {
                // The kit is downloaded, or taken from an archive the user already has; setup checks it the same either way.
                if b["file"] as? Bool == true {
                    let panel = NSOpenPanel(); panel.title = L10n.text("Choose the macOS 27 support archive")
                    panel.canChooseDirectories = false; panel.allowsMultipleSelection = false
                    guard panel.runModal() == .OK, let u = panel.url else { send("run", ["state": "cancelled", "mode": "goldengate"]); break }
                    extra += ["--v3-kit-file", u.path]
                }
                run(mode: "goldengate", pkg: "", efi: b["efi"] as? String ?? "auto", extra: extra); break
            }
            if step == "remove" {
                // Takes macOS 27 and everything on its volumes away: only on an explicit yes.
                let a = NSAlert(); a.alertStyle = .critical
                a.messageText = L10n.text("Remove macOS 27 from this Mac?")
                a.informativeText = L10n.text("This puts the startup files back as they were before Golden Gate and erases the macOS 27 that Liberator put on this Mac, with everything saved inside it: its files, apps, accounts and settings. It cannot be undone. The macOS you are using now is not touched.\n\nThe downloads are kept, so preparing again does not download again.")
                a.addButton(withTitle: L10n.text("Cancel")); a.addButton(withTitle: L10n.text("Remove macOS 27"))
                guard a.runModal() == .alertSecondButtonReturn else { send("run", ["state": "cancelled", "mode": "goldengate"]); break }
                extra.append("--confirm")
            }
            if step == "clear-downloads" {
                let a = NSAlert()
                a.messageText = L10n.text("Clear the Golden Gate downloads?")
                a.informativeText = L10n.text("Liberator keeps what it downloaded for macOS 27 (about 27 GB) so that another try does not download it again. Clearing frees that space; the next Prepare for Golden Gate downloads it again. A macOS 27 that is already installed is not affected.")
                a.addButton(withTitle: L10n.text("Cancel")); a.addButton(withTitle: L10n.text("Clear downloads"))
                guard a.runModal() == .alertSecondButtonReturn else { send("run", ["state": "cancelled", "mode": "goldengate"]); break }
                extra.append("--confirm")
            }
            if step == "drivers-off" || step == "drivers-on" {
                let off = step == "drivers-off"
                let a = NSAlert()
                a.messageText = off ? L10n.text("Turn off the unproven drivers for macOS 27?") : L10n.text("Turn the drivers back on for macOS 27?")
                a.informativeText = off
                    ? L10n.text("Some of this PC's own drivers (keyboard, trackpad, battery and the like) load on macOS 27 without having been proven there. If macOS 27 did not reach its desktop, one of them may be the reason. This turns them off for macOS 27 only; they keep working on the macOS you are using now. Afterwards press Send logs, so the driver can be fixed.")
                    : L10n.text("This takes back every driver you turned off for macOS 27. They load there again at the next start.")
                a.addButton(withTitle: L10n.text("Cancel")); a.addButton(withTitle: off ? L10n.text("Turn off drivers") : L10n.text("Turn on drivers"))
                guard a.runModal() == .alertSecondButtonReturn else { send("run", ["state": "cancelled", "mode": "goldengate"]); break }
                extra.append("--confirm")
            }
            if !kit.isEmpty { extra += ["--v3-kit", kit] }
            // Install: the account comes over unless the page's box for a new Mac is ticked. The script's own default,
            // with no name passed, is Apple's Setup Assistant.
            if step == "installer", b["bringAccount"] as? Bool == true { extra += ["--bring-account", NSUserName()] }
            if step == "installer" { extra += GoldenGate.sizeArgs(b["sizeGB"]) }
            if step == "activate" {
                // The one step that changes how this Mac starts: it runs only on an explicit yes.
                let a = NSAlert()
                a.messageText = L10n.text("Start this Mac from the macOS 27 startup files?")
                a.informativeText = L10n.text("The macOS 26 startup files are kept beside them, and Cancel Golden Gate (from macOS 26) puts them back. Keep your OpenCore USB stick: it still starts macOS 26 if the new files do not.")
                a.addButton(withTitle: L10n.text("Cancel")); a.addButton(withTitle: L10n.text("Use the macOS 27 files"))
                guard a.runModal() == .alertSecondButtonReturn else {
                    send("run", ["state": "cancelled", "mode": "goldengate"]); break
                }
                extra.append("--confirm")
            }
            run(mode: "goldengate", pkg: "", efi: b["efi"] as? String ?? "auto", extra: extra)
        case "swupdate": NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.Software-Update-Settings.extension")!)
        default: break
        }
    }

    var pendingDownload: (id: Int, plan: DownloadPlan)? = nil
    var runningSetup = false
    lazy var downloadSession = URLSession(configuration: .default, delegate: self, delegateQueue: .main)
    var latest: (version: String, name: String, url: URL, sha: String, sig: String?)? = nil
    var latestApp: (version: String, name: String, url: URL, sha: String, sig: URL?)? = nil
    /// The AMD/Intel driver package on disk, matching its pin: the copy already downloaded, else a fresh download.
    /// nil (and the reason sent to the window) when none is published or the download does not match.
    var gpuPackageSha = ""   // the SHA-256 of the AMD/Intel package gpuPackage() last returned (release pin or test build)
}

let argv = CommandLine.arguments
func table() -> [String: Any] {
    guard let d = try? Data(contentsOf: Bundle.main.resourceURL!.appendingPathComponent("nvidia_gsp_ids.json")) else { return [:] }
    return (try? JSONSerialization.jsonObject(with: d) as? [String: Any]) ?? [:]
}
if argv == [argv[0], "--hardware-map"] {
    var map = HardwareMap.collect()
    var bytesWritten = 0
    guard HardwareMapWorker.emitCheckpoint(map, phase: "baseline", bytesWritten: &bytesWritten) else { exit(75) }
    map["peripheral_facts"] = NativePeripheralFacts.collect()
    guard HardwareMapWorker.emitCheckpoint(map, phase: "final", bytesWritten: &bytesWritten) else { exit(75) }
    exit(0)
}
if argv.contains("--scan") { print(json(App.scanMac(table()))); exit(0) }
// the EFI check on a folder nullmoth-setup.sh --efi-read already filled (no password prompt; for tests and support)
if let i = argv.firstIndex(of: "--efi-check"), i + 1 < argv.count {
    let out = EfiCheck.check(folder: URL(fileURLWithPath: argv[i + 1]), rules: Bundle.main.resourceURL!.appendingPathComponent("efi_rules.json"))
    print(json(out)); exit(out["ok"] as? Bool == true ? 0 : 1)
}
if argv.contains("--usb") { print(json(usbControllers())); exit(0) }
if let i = argv.firstIndex(of: "--crash-report"), i + 1 < argv.count {
    let cr = driverCrashes(sinceInstallOnly: false)
    let ok = !cr.isEmpty && writeReport(cr, to: URL(fileURLWithPath: argv[i + 1]))
    print(json(["crashes": cr.map(\.lastPathComponent), "written": ok])); exit(ok ? 0 : 1)
}
// the AMD/Intel test program's once-per-start report (its login item runs this; see TesterLane.swift)
if argv.contains("--tester-report") { exit(Tester.report()) }
// the one-time "reached the desktop" confirmation, sent at the first login after an install (its login item runs this;
// see ReachedDesktop.swift). It removes its own login item once it has sent, so nothing is left running.
if argv.contains("--reached-desktop") { exit(ReachedDesktop.report()) }
let app = NSApplication.shared
let delegate = App()
app.delegate = delegate
app.setActivationPolicy(.regular)
app.run()

