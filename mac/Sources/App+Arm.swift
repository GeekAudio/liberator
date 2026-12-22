import Cocoa
import Foundation
import UniformTypeIdentifiers

extension App {
    func armStatus(_ extra: [String: Any] = [:]) {
        DispatchQueue.global(qos: .userInitiated).async {
            var s: [String: Any] = ["kind": "status", "installed": ArmApps.isInstalled]
            if ArmApps.isInstalled {
                s["check"] = ArmApps.check()
                let l = ArmApps.list(); s["apps"] = l.apps
                if let why = l.why { s["listWhy"] = why }
                s["brew"] = ArmApps.brewStatus()
            }
            for (k, v) in extra { s[k] = v }
            DispatchQueue.main.async { s["translating"] = ArmApps.job != nil; self.send("arm", s) }
        }
    }

    func armFail(_ why: String) { DispatchQueue.main.async { self.send("arm", ["kind": "error", "why": why]) } }
    func armBusy(_ text: String) { DispatchQueue.main.async { self.send("arm", ["kind": "busy", "text": text]) } }

    func armAction(_ b: [String: Any]) {
        switch b["op"] as? String ?? "" {
        case "status": armStatus(); armWindowsRequest()
        case "check": armBusy("Checking this Mac..."); armStatus()
        case "on": armTurnOn(source: b["from"] as? String == "windows" ? ArmApps.windowsSource : "user")
        case "notNow":
            // the banner's "Not now": a decision, so it does not come back; the card's own Turn on still works
            if ArmApps.decision() == nil { ArmApps.saveDecision(on: false, source: ArmApps.windowsSource, skipped: "not now") }
            armStatus()
        case "off": armTurnOff()
        case "clt":
            // Apple's own installer window; no password is needed to ask for it
            let p = Process(); p.executableURL = URL(fileURLWithPath: "/usr/bin/xcode-select"); p.arguments = ["--install"]
            p.standardOutput = FileHandle.nullDevice; p.standardError = FileHandle.nullDevice
            do { try p.run(); armBusy("macOS is asking to install the Command Line Tools. When that finishes, press Check this Mac.") }
            catch { armFail("Could not ask macOS for the Command Line Tools: \(error.localizedDescription)") }
        case "translate": armTranslate()
        case "brew": armBrew(pick: b["pick"] as? String ?? "", primary: b["primary"] as? String ?? "")
        case "cancel": ArmApps.job?.stop()
        case "open":
            guard let path = b["path"] as? String, ArmApps.inOutputDir(path) else { return armFail("That app is not in the NullMoth ARM folder.") }
            if !NSWorkspace.shared.open(URL(fileURLWithPath: path)) { armFail("macOS could not open \(URL(fileURLWithPath: path).lastPathComponent).") }
        case "remove":
            guard let name = b["name"] as? String, ArmApps.validAppName(name) else { return armFail("That is not a translated app.") }
            guard ArmApps.job == nil else { return armFail("Wait for the translation to finish, or cancel it, first.") }
            armBusy("Removing \(name)...")
            DispatchQueue.global(qos: .userInitiated).async {
                if let why = ArmApps.remove(name) { self.armFail(why) }
                self.armStatus()
            }
        default: break
        }
    }

    /// Turn on, from the card's button (source "user") or from the 1401 for Windows banner's button: the same verified
    /// path either way, and only ever after the user pressed it. From the banner, a failure installs nothing and is
    /// recorded as off with its reason, so the banner does not come back; a failed press of the card's own button records
    /// nothing, so the user can simply try again.
    func armTurnOn(source: String = "user") {
        let auto = source != "user"
        let lead = auto ? "1401 for Windows asked for ARM apps. " : ""
        armBusy(lead + "Reading the ARM translator package list...")
        DispatchQueue.global(qos: .userInitiated).async {
            let fail = { (why: String) in
                if auto { ArmApps.saveDecision(on: false, source: source, skipped: why) }
                self.armFail((auto ? "ARM apps (asked for in 1401 for Windows): not set up - " : "") + why)
            }
            if auto, let why = ArmApps.cpuGate(features: ArmApps.cpuFeatures()) { return fail("Not installed: \(why).") }
            guard let b = ArmApps.latest() else { return fail("Could not read the ARM translator package list from nullmothsystems.com.") }
            self.armBusy(lead + "Downloading the ARM translator \(b.version) and checking its signature...")
            let got = ArmApps.fetch(b)
            guard let path = got.path, let digest = got.sha256 else { return fail("Not installed: \(got.why ?? "the package could not be checked").") }
            guard let cmd = ArmApps.installCommand(package: path, sha: digest) else { return fail("Not installed: the package list is malformed.") }
            self.armBusy(lead + "Waiting for your Mac password (a macOS window asks for it) to install the ARM translator...")
            DispatchQueue.main.async { NSApp.activate(ignoringOtherApps: true) }
            let r = Privileged.run(cmd, timeout: 20 * 60)
            if r.cancelled { return fail("Not installed: the password prompt was cancelled.") }
            guard r.output.contains(ArmApps.installedMarker), ArmApps.isInstalled else {
                let tail = r.output.split(whereSeparator: \.isNewline).suffix(6).joined(separator: "\n")
                return fail("The ARM translator did not install. " + redact(r.error ?? "") + (tail.isEmpty ? "" : "\n" + redact(tail)))
            }
            let remembered = ArmApps.saveDecision(on: true, source: source)
            self.armStatus(["note": lead + "On: the ARM translator \(b.version) is installed."
                            + (remembered ? "" : " 1401 could not save this choice, so it may ask again.")])
        }
    }

    /// A 1401 for Windows request, shown once: at the first app launch after a driver install, when the profile setup
    /// saved under /Library/NullMoth asks for ARM apps and nothing is decided yet, the page opens the ARM card with a
    /// banner. Nothing is installed until the user presses Turn on there; Turn on, Turn off and "Not now" all record a
    /// decision, which hides the banner for good. A CPU that cannot run translated apps gets the reason, not the button.
    func armWindowsRequest() {
        guard !ArmApps.autoChecked else { return }
        ArmApps.autoChecked = true
        DispatchQueue.global(qos: .userInitiated).async {
            var records: [[String: Any]] = []
            if let d = try? Data(contentsOf: URL(fileURLWithPath: ArmApps.installedProfile)),
               let j = try? JSONSerialization.jsonObject(with: d) as? [String: Any] { records.append(j) }
            guard let banner = ArmApps.banner(request: ArmApps.windowsRequest(records), decision: ArmApps.decision(),
                                              driverInstalled: !App.recordedDriverVersion().isEmpty,
                                              cpuFeatures: ArmApps.cpuFeatures()) else { return }
            DispatchQueue.main.async { self.send("arm", banner) }
        }
    }

    func armTurnOff() {
        let a = NSAlert()
        a.messageText = "Turn off ARM apps?"
        a.informativeText = "This removes the ARM translator and every app it translated for you (the copies in Applications > NullMoth ARM). Your original apps and the NullMoth driver are not touched. An ARM Homebrew in /opt/homebrew stops working until ARM apps is turned on again; an Intel Homebrew in /usr/local is not affected. macOS asks for your password."
        a.addButton(withTitle: "Turn off"); a.addButton(withTitle: "Cancel")
        guard a.runModal() == .alertFirstButtonReturn else { return armStatus() }
        ArmApps.job?.stop()
        guard let cmd = ArmApps.uninstallCommand(user: NSUserName()) else { return armFail("Your account name cannot be passed to the uninstaller.") }
        armBusy("Waiting for your Mac password (a macOS window asks for it) to remove the ARM translator...")
        DispatchQueue.global(qos: .userInitiated).async {
            let r = Privileged.run(cmd, timeout: 10 * 60)
            if r.cancelled { return self.armFail("Still on: the password prompt was cancelled.") }
            guard r.output.contains(ArmApps.removedMarker), !ArmApps.isInstalled else {
                let tail = r.output.split(whereSeparator: \.isNewline).suffix(6).joined(separator: "\n")
                return self.armFail("The ARM translator was not fully removed. " + redact(r.error ?? "") + (tail.isEmpty ? "" : "\n" + redact(tail)))
            }
            // the downloaded package is no longer needed either
            let fm = FileManager.default
            for f in (try? fm.contentsOfDirectory(atPath: support.path)) ?? [] where ArmApps.validPackageName(f) {
                SoftFail.value("remove saved ARM file") { try fm.removeItem(at: support.appendingPathComponent(f)) }
            }
            ArmApps.saveDecision(on: false, source: "user")
            self.armStatus(["note": "Off: the ARM translator and its translated apps are removed."])
        }
    }

    func armTranslate() {
        guard ArmApps.job == nil else { return armFail("A translation is already running.") }
        guard ArmApps.isInstalled else { return armFail("Turn ARM apps on first.") }
        let panel = NSOpenPanel()
        panel.allowedContentTypes = [.applicationBundle] + (UTType("com.apple.itunes.ipa").map { [$0] } ?? [])
        panel.directoryURL = URL(fileURLWithPath: "/Applications")
        panel.prompt = "Translate"
        panel.message = "Pick an app built for Apple silicon, or an iPhone or iPad app (.ipa) you built yourself. Your original stays as it is; the copy goes to Applications > NullMoth ARM."
        guard panel.runModal() == .OK, let picked = panel.url else { return armStatus() }
        let name = picked.deletingPathExtension().lastPathComponent
        armBusy("Checking this Mac before translating \(name)...")
        DispatchQueue.global(qos: .userInitiated).async {
            let c = ArmApps.check()
            guard c["ok"] as? Bool == true else {
                return self.armFail("Not translated: \(c["why"] as? String ?? "this Mac did not pass the check").")
            }
            var app = picked
            if picked.pathExtension.lowercased() == "ipa" {
                self.armBusy("Preparing \(name) as a Mac app...")
                let made = ArmApps.wrapIpa(picked)
                guard let wrapped = made.app else { return self.armFail("Not translated: \(made.why ?? "the iPhone app could not be prepared").") }
                app = wrapped
            }
            DispatchQueue.main.async {
                guard ArmApps.job == nil else { return self.armFail("A translation is already running.") }
                self.armRunJob(ArmApps.Job(app: app), name: name, what: "app")
            }
        }
    }

    /// Runs one nm-arm job as this user (main thread): progress lines reach the page, then one "done" event. `what`
    /// tells the page which success sentence to show ("app": a translated app, "brew": Homebrew).
    func armRunJob(_ job: ArmApps.Job, name: String, what: String) {
        ArmApps.job = job
        var last: [String: Any] = [:]
        let why = job.start(line: { p in
            DispatchQueue.main.async { last = p; var e = p; e["kind"] = "progress"; e["app"] = name; self.send("arm", e) }
        }, done: { status, cancelled, stderr in
            DispatchQueue.main.async {
                if ArmApps.job === job { ArmApps.job = nil }
                if cancelled {
                    let why = what == "brew" ? "Cancelled. What was already set up stays; Set up Homebrew again continues from there."
                                             : "Cancelled. Nothing was added."
                    self.send("arm", ["kind": "done", "ok": false, "app": name, "what": what, "why": why])
                } else if status == 0 && (last["stage"] as? String ?? "") != "error" {
                    self.send("arm", ["kind": "done", "ok": true, "app": name, "what": what, "msg": last["msg"] as? String ?? ""])
                } else {
                    let msg = (last["stage"] as? String) == "error" ? (last["msg"] as? String ?? "") : ""
                    let detail = !msg.isEmpty ? msg : (stderr.isEmpty ? "nm-arm exited \(status)" : String(stderr.suffix(600)))
                    self.send("arm", ["kind": "done", "ok": false, "app": name, "what": what, "why": redact(detail)])
                }
                self.armStatus()
            }
        })
        if let why { ArmApps.job = nil; self.armFail(why) }
        else { self.send("arm", ["kind": "progress", "app": name, "stage": "start", "pct": 0, "msg": "Starting..."]) }
    }

    /// Set up Homebrew: the ARM one (/opt/homebrew, translated), the Intel one (/usr/local, native), or both. One
    /// password prompt creates the folders; the rest runs as the user with progress in the card.
    func armBrew(pick: String, primary: String) {
        guard ArmApps.job == nil else { return armFail("Wait for the translation to finish, or cancel it, first.") }
        guard ArmApps.isInstalled else { return armFail("Turn ARM apps on first: Homebrew is set up by the ARM translator.") }
        guard let args = ArmApps.brewSetupArguments(pick: pick, primary: primary) else { return armFail("That is not a Homebrew choice.") }
        let wantArm = pick != "intel", wantIntel = pick != "arm"
        let a = NSAlert()
        a.messageText = "Set up Homebrew?"
        a.informativeText = (wantArm ? "ARM Homebrew goes in /opt/homebrew and installs Homebrew's Apple-silicon packages, translated for this Mac (the first install of a big package can take a while). " : "")
            + (wantIntel ? "Intel Homebrew goes in /usr/local and runs natively; Homebrew no longer publishes Intel packages for most formulae, so it usually builds them from source. " : "")
            + "In Terminal, brew is the \(primary == "arm" ? "ARM" : "Intel") one; abrew is always ARM and ibrew always Intel. macOS asks for your password once, to create the folders."
        a.addButton(withTitle: "Set up"); a.addButton(withTitle: "Cancel")
        guard a.runModal() == .alertFirstButtonReturn else { return armStatus() }
        armBusy("Checking this Mac before setting up Homebrew...")
        DispatchQueue.global(qos: .userInitiated).async {
            if wantArm {
                let c = ArmApps.check()
                guard c["ok"] as? Bool == true else {
                    return self.armFail("ARM Homebrew needs a Mac that passes the check: \(c["why"] as? String ?? "this Mac did not pass").")
                }
            }
            guard let cmd = ArmApps.brewRootCommand(user: NSUserName(), arm: wantArm, intel: wantIntel) else {
                return self.armFail("Your account name cannot be passed to the folder step.")
            }
            self.armBusy("Waiting for your Mac password (a macOS window asks for it) to create the Homebrew folders...")
            DispatchQueue.main.async { NSApp.activate(ignoringOtherApps: true) }
            let r = Privileged.run(cmd, timeout: 5 * 60)
            if r.cancelled { return self.armFail("Homebrew was not set up: the password prompt was cancelled.") }
            guard r.output.contains(ArmApps.brewDirsMarker) else {
                let tail = r.output.split(whereSeparator: \.isNewline).suffix(6).joined(separator: "\n")
                return self.armFail("The Homebrew folders could not be created. " + redact(r.error ?? "") + (tail.isEmpty ? "" : "\n" + redact(tail)))
            }
            DispatchQueue.main.async {
                guard ArmApps.job == nil else { return self.armFail("A translation is already running.") }
                self.armRunJob(ArmApps.Job(arguments: args), name: "Homebrew", what: "brew")
            }
        }
    }
}
