// 1401
// Copyright (c) 2026 NullMoth Systems. SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

import Cocoa
import CryptoKit
import IOKit
import Metal
import WebKit
import UniformTypeIdentifiers

extension App {
    static func releaseAppVersion(_ name: String) -> String? {
        guard let match = name.range(of: #"^Liberator-Mac-([0-9]+\.[0-9]+(?:\.[0-9]+)?)\.zip$"#, options: .regularExpression) else { return nil }
        return String(name[match].dropFirst("Liberator-Mac-".count).dropLast(".zip".count))
    }
    var appVersion: String { Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String ?? "0" }
    static func releaseDriverVersion(_ name: String) -> String? {
        guard let match = name.range(of: #"^nullmoth-nvidia-([0-9]+\.[0-9]+(?:\.[0-9]+)?)\.tar\.gz$"#, options: .regularExpression) else { return nil }
        return String(name[match].dropFirst("nullmoth-nvidia-".count).dropLast(".tar.gz".count))
    }
    static func versionKey(_ v: String) -> [Int] { v.split(separator: ".").map { Int($0) ?? 0 } }
    static func newer(_ a: String, than b: String) -> Bool {
        let x = versionKey(a), y = versionKey(b)
        for i in 0..<max(x.count, y.count) { let p = i < x.count ? x[i] : 0, q = i < y.count ? y[i] : 0; if p != q { return p > q } }
        return false
    }
    static func recordedDriverVersion() -> String {
        let rec = (try? String(contentsOfFile: "/Library/NullMoth/driver-version", encoding: .utf8))?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        if !rec.isEmpty { return rec }
        // A driver installed without leaving the record (put on from the 1401 stick, or older than the record) showed no
        // version, and Check for updates then offered the update every time (Discord). Every package since 2.1
        // stamps its version into NVRM.kext, so that is the fallback; an unstamped kext (0.1) stays unknown.
        let plist = NSDictionary(contentsOfFile: "/Library/Extensions/NVRM.kext/Contents/Info.plist")
        let v = plist?["CFBundleShortVersionString"] as? String ?? ""
        return v.range(of: #"^[0-9]+\.[0-9]+\.[0-9]+$"#, options: .regularExpression) != nil ? v : ""
    }
    /// The macOS major the driver was last set up for (written by setup), or nil when there is no record.
    static func recordedDriverOsMajor() -> Int? {
        guard let s = try? String(contentsOfFile: "/Library/NullMoth/os-major", encoding: .utf8) else { return nil }
        return Int(s.trimmingCharacters(in: .whitespacesAndNewlines))
    }
    func installedDriverVersion() -> String { App.recordedDriverVersion() }
    func checkUpdate() {
        // early updates first ask the site's channels file which pre-release (if any) is offered; everyone else, and
        // an early install whose channels file cannot be read, gets /releases/latest
        guard UpdateChannel.isOn else { return checkRelease(UpdateChannel.latestURL, early: false) }
        var crq = URLRequest(url: UpdateChannel.channelsURL); crq.timeoutInterval = 15
        timedSession(15).dataTask(with: crq) { data, resp, err in
            let doc = (err == nil && (resp as? HTTPURLResponse)?.statusCode == 200) ? data.flatMap { try? JSONSerialization.jsonObject(with: $0) } : nil
            self.checkRelease(UpdateChannel.releaseURL(early: true, channels: doc), early: true)
        }.resume()
    }
    func checkRelease(_ url: URL, early: Bool) {
        var rq = URLRequest(url: url); rq.setValue("application/vnd.github+json", forHTTPHeaderField: "Accept"); rq.timeoutInterval = 30
        timedSession(30).dataTask(with: rq) { data, resp, err in
            let fail: (String) -> Void = { self.send("upd", ["state": "error", "why": $0]) }
            guard err == nil, (resp as? HTTPURLResponse)?.statusCode == 200, let data,
                  let payload = try? JSONSerialization.jsonObject(with: data),
                  let j = UpdateChannel.pick(payload, early: early),
                  j["assets"] is [[String: Any]] else {
                if let m = self.mirrorRelease() { return self.processRelease(m, early: early) }
                return fail("could not reach the release list (\(err?.localizedDescription ?? "HTTP \((resp as? HTTPURLResponse)?.statusCode ?? 0)"))") }
            self.processRelease(j, early: early)
        }.resume()
    }
    /// The release list when GitHub's API does not answer: the site's channels file names the stable version, and the
    /// site's copy of that release's SHA256SUMS.txt names its files. Each file keeps its GitHub address (and falls back to
    /// the mirror when downloaded); every file is still checked against SHA256SUMS.txt and the release signature, and a
    /// package older than the installed driver is still refused.
    func mirrorRelease() -> [String: Any]? {
        guard let cd = syncGet(UpdateChannel.channelsURL, timeout: 15),
              let doc = (try? JSONSerialization.jsonObject(with: cd)) as? [String: Any],
              let stable = doc["stable"] as? [String: Any], let v = stable["version"] as? String,
              v.range(of: #"^[0-9]+(\.[0-9]+)*$"#, options: .regularExpression) != nil,
              let sums = URL(string: mirrorBase + "v" + v + "/SHA256SUMS.txt"),
              let sd = syncGet(sums, timeout: 30), let txt = String(data: sd, encoding: .utf8) else { return nil }
        let base = "https://github.com/nullmoth/nvidia-macos-driver/releases/download/v\(v)/"
        var assets: [[String: Any]] = [["name": "SHA256SUMS.txt", "browser_download_url": base + "SHA256SUMS.txt"]]
        for l in txt.split(separator: "\n") {
            guard let n = l.split(whereSeparator: { $0 == " " || $0 == "\t" }).last.map(String.init), n != "SHA256SUMS.txt",
                  n.range(of: #"^[A-Za-z0-9][A-Za-z0-9._-]*$"#, options: .regularExpression) != nil else { continue }
            assets.append(["name": n, "browser_download_url": base + n])
        }
        return ["tag_name": "v\(v)", "prerelease": false, "assets": assets]
    }
    func processRelease(_ j: [String: Any], early: Bool) {
            let fail: (String) -> Void = { self.send("upd", ["state": "error", "why": $0]) }
            let assets = j["assets"] as? [[String: Any]] ?? []
            let prerelease = j["prerelease"] as? Bool ?? false
            var pkg: (String, String, URL)? = nil; var sums: URL? = nil; var appz: (String, String, URL)? = nil
            for a in assets {
                guard let n = a["name"] as? String, let u = (a["browser_download_url"] as? String).flatMap(URL.init(string:)), u.scheme == "https" else { continue }
                if n == "SHA256SUMS.txt" { sums = u }
                if let version = App.releaseAppVersion(n), appz == nil || App.newer(version, than: appz!.0) { appz = (version, n, u) }
                if let version = App.releaseDriverVersion(n), pkg == nil || App.newer(version, than: pkg!.0) {
                    pkg = (version, n, u)
                }
            }
            guard let pkg, let sums else { return fail("the latest release has no driver package or no SHA256SUMS.txt") }
            DispatchQueue.global(qos: .userInitiated).async {
                guard let sd = syncGetMirrored(sums, timeout: 30), let txt = String(data: sd, encoding: .utf8) else { return fail("could not read SHA256SUMS.txt") }
                let sha = txt.split(separator: "\n").compactMap { l -> String? in
                    let f = l.split(whereSeparator: { $0 == " " || $0 == "\t" }); return f.count >= 2 && f.last.map(String.init) == pkg.1 ? String(f[0]).lowercased() : nil }.first ?? ""
                guard sha.count == 64 else { return fail("SHA256SUMS.txt does not list \(pkg.1)") }
                let shaOf: (String) -> String = { name in txt.split(separator: "\n").compactMap { l -> String? in
                    let f = l.split(whereSeparator: { $0 == " " || $0 == "\t" }); return f.count >= 2 && f.last.map(String.init) == name ? String(f[0]).lowercased() : nil }.first ?? "" }
                let appSha = appz.map { shaOf($0.1) } ?? ""
                // The release carries a detached Ed25519 signature named "<app zip>.sig" beside the app zip; its URL
                // is remembered so updateApp() can verify it against the compiled-in release key before unpacking.
                let appSig: URL? = appz.flatMap { a in assets.compactMap { x -> URL? in
                    guard let n = x["name"] as? String, n == a.1 + ".bsig",
                          let u = (x["browser_download_url"] as? String).flatMap(URL.init(string:)), u.scheme == "https" else { return nil }
                    return u }.first }
                // the package's detached signature, read now (off the main thread) and checked before anything installs it
                let pkgSig: String? = assets.compactMap { x -> URL? in
                    guard let n = x["name"] as? String, n == pkg.1 + ".bsig",
                          let u = (x["browser_download_url"] as? String).flatMap(URL.init(string:)), u.scheme == "https" else { return nil }
                    return u }.first.flatMap { syncGetMirrored($0, timeout: 30) }.flatMap { String(data: $0, encoding: .utf8) }
                DispatchQueue.main.async {
                    self.latest = (pkg.0, pkg.1, pkg.2, sha, pkgSig)
                    if let a = appz, appSha.count == 64 { self.latestApp = (a.0, a.1, a.2, appSha, appSig) }
                }
                let have = self.installedDriverVersion()
                let appNewer = appz.map { appSha.count == 64 && App.newer($0.0, than: self.appVersion) } ?? false
                // outside macOS 15 and 26 a driver release is never offered (the app's own update still is)
                let driverOK = OSGate.driverInstallAllowed(major: OSGate.currentMajor)
                self.send("upd", ["state": "checked", "latest": pkg.0, "installed": have,
                                  "newer": driverOK && (have.isEmpty || App.newer(pkg.0, than: have)),
                                  "app": appz?.0 ?? "", "appHave": self.appVersion, "appNewer": appNewer,
                                  "channel": early ? "early" : "stable", "prerelease": prerelease])
            }
    }
    func startDownload(name: String, sha: String, url: URL, efi: String?, fromRelease: Bool = false, sig: String? = nil) {
        // A click while busy used to return silently, leaving "Downloading the newest driver..." on screen for good.
        if pendingDownload != nil { send("dl", ["state": "error", "why": "a download is already running; wait for it to finish"]); return }
        if runningSetup { send("dl", ["state": "error", "why": "setup is still running; try again when it has finished"]); return }
        do { try FileManager.default.createDirectory(at: support, withIntermediateDirectories: true) }
        catch { send("dl", ["state": "error", "why": error.localizedDescription]); return }
        let task = downloadSession.downloadTask(with: url)
        pendingDownload = (task.taskIdentifier, DownloadPlan(name: name, sha: sha, efi: efi, fromRelease: fromRelease, sig: sig, mirror: mirrorURL(url)))
        send("dl", ["state": "start"])
        task.resume()
    }
    func updateDriver(efi: String) {
        guard OSGate.driverInstallAllowed(major: OSGate.currentMajor) else {
            send("upd", ["state": "error", "why": OSGate.refusal(major: OSGate.currentMajor)]); return }
        guard let l = latest else { send("upd", ["state": "error", "why": "check for an update first"]); return }
        // Refused before the choice is offered: Cancel must never drop a download that is already running, and a chosen
        // file must not start a second install while one runs (run() would return without a word).
        if pendingDownload != nil { send("dl", ["state": "error", "why": "a download is already running; wait for it to finish"]); return }
        if runningSetup { send("dl", ["state": "error", "why": "setup is still running; try again when it has finished"]); return }
        let alert = NSAlert()
        alert.icon = NSApplication.shared.applicationIconImage
        alert.messageText = L10n.text("Download a driver, or choose a driver file from your Mac.")
        alert.addButton(withTitle: L10n.text("Download Driver"))
        alert.addButton(withTitle: L10n.text("Choose Driver File…"))
        alert.addButton(withTitle: L10n.text("Cancel"))
        alert.beginSheetModal(for: window) { [self] response in
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.3) { [unowned self] in
                switch response {
                case .alertFirstButtonReturn:
                    startDownload(name: l.name, sha: l.sha, url: l.url, efi: efi, fromRelease: true, sig: l.sig)
                case .alertSecondButtonReturn:
                    selectLocalDriverFile(name: l.name, sha: l.sha, efi: efi, sig: l.sig)
                case .alertThirdButtonReturn:
                    cancelUpdateDriver()
                default: break
                }
            }
        }
    }
    /// An Intel storage controller in RAID / VMD mode (PCI class 01:04 or the Volume Management Device class 01:08 at 8086) is on
    /// this machine: the drives behind it are hidden from macOS, so the page explains the external-drive route.
    static func hasVmdOrRaid() -> Bool {
        services("IOPCIDevice").contains { s in
            defer { IOObjectRelease(s) }
            guard u32(s, "vendor-id").map({ $0 & 0xffff }) == 0x8086, let cls = u32(s, "class-code") else { return false }
            return cls >> 8 == 0x0104 || cls >> 8 == 0x0108 && (u32(s, "device-id").map { [0x467F, 0x9A0B, 0xA77F, 0x7D0B, 0xB60B, 0x09AB].contains($0 & 0xffff) } ?? false)
        }
    }
    /// The package for a root action: chosen here from the packages this app found, the first that hashes to the SHA-256
    /// compiled into the app (PackagePin). Nothing the page sends names it, and the hash setup gets is that pin.
    func rootPackage() -> (path: String, sha: String)? {
        PackagePin.choose(candidates: App.findPackages().compactMap { $0["path"] }, pinnedSha: Package.sha256, hash: { sha256(URL(fileURLWithPath: $0)) })
    }
    func selectLocalDriverFile(name: String, sha: String, efi: String?, sig: String?) {
        let panel = NSOpenPanel()
        panel.directoryURL = FileManager.default.urls(for: .downloadsDirectory, in: .userDomainMask).first
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        panel.allowsMultipleSelection = false
        panel.allowedContentTypes = [.zip, .gzip]
        panel.title = L10n.text("Choose a Driver File")
        panel.message = L10n.text("Select a driver file to install.")
        panel.prompt = L10n.text("Choose")
        panel.beginSheetModal(for: window) { [unowned self] response in
            guard response == .OK, let url = panel.url else {
                cancelUpdateDriver()
                return
            }
            // The chosen file is installed only when it is byte for byte the package the release lists: the same
            // SHA-256 from SHA256SUMS.txt that a download is checked against. It is copied first and the copy is the one
            // checked and installed, so the file cannot change between the check and the install.
            let tmpDir = support.appendingPathComponent("local-\(UUID().uuidString)")
            let tmpURL = tmpDir.appendingPathComponent(name)
            defer { try? FileManager.default.removeItem(at: tmpDir) }
            do {
                try FileManager.default.createDirectory(at: tmpDir, withIntermediateDirectories: true)
                try FileManager.default.copyItem(at: url, to: tmpURL)
            } catch { send("dl", ["state": "error", "why": "could not read \(url.lastPathComponent): \(error.localizedDescription)"]); return }
            guard sha256(tmpURL) == sha else {
                send("dl", ["state": "error", "why": "\(url.lastPathComponent) is not \(name) (its SHA-256 does not match the release), so nothing was installed"])
                return
            }
            processDriverFile(at: tmpURL, plan: DownloadPlan(name: name, sha: sha, efi: efi, fromRelease: true, sig: sig))
        }
    }
    func cancelUpdateDriver() {
        // "dl" error, not "upd" error: it gives the Update driver button back instead of hiding it
        send("dl", ["state": "error", "why": "Driver update cancelled. Nothing was changed."])
    }
    /// The YT6801 flow. "get" downloads the author's pinned installer, checks size and SHA-256, unpacks it and opens it;
    /// "check" asks macOS about the extension. Nothing is installed here: the author's app does that, and macOS asks the user.
    func yt6801(_ op: String) {
        func say(_ state: String, _ text: String) { send("yt6801", ["state": state, "text": L10n.text(text)]) }
        guard NetDriver.offered(pci: pciIds(), major: ProcessInfo.processInfo.operatingSystemVersion.majorVersion) else {
            say("error", L10n.format("This Mac does not show a YT6801 adapter on macOS %@, so nothing was downloaded.", String(NetDriver.macOSMajor))); return }
        if op == "check" {
            let state = NetDriver.extensionState(sh("/usr/bin/systemextensionsctl", ["list"]))
            if case .other(let why) = state {
                say("checked", L10n.format("macOS lists the YT6801 extension as \"%@\", which is not active. Open the author's installer again, or see %@.", why, NetDriver.page))
            } else { say("checked", NetDriver.say(state)) }
            return
        }
        guard let url = URL(string: NetDriver.url), url.host == "github.com", let data = syncGet(url, timeout: 60) else {
            say("error", L10n.format("Could not download the author's installer. Try again, or get it from %@.", NetDriver.page)); return }
        if let why = NetDriver.refusal(data) {
            let reason = data.count == NetDriver.size ? L10n.text(why) : L10n.format("the file is %@ bytes, the author's release is %@", String(data.count), String(NetDriver.size))
            say("error", L10n.format("Refused: %@. Nothing was opened.", reason)); return
        }
        let dir = support.appendingPathComponent("yt6801-\(NetDriver.tag)")
        SoftFail.value("remove the update work folder") { try FileManager.default.removeItem(at: dir) }
        let archive = dir.appendingPathComponent("YT6801-Installer.zip")
        do { try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true); try data.write(to: archive) }
        catch { say("error", L10n.format("Could not save the installer: %@", error.localizedDescription)); return }
        _ = sh("/usr/bin/ditto", ["-x", "-k", archive.path, dir.path])
        guard let app = (try? FileManager.default.contentsOfDirectory(atPath: dir.path))?.first(where: { $0.hasSuffix(".app") }) else {
            say("error", "The installer did not unpack. Nothing was opened."); return }
        NSWorkspace.shared.open(dir.appendingPathComponent(app))
        let opened = L10n.format("The author's installer (%@, %@, %@) is open. Press its install button, then approve the extension when macOS asks.", NetDriver.author, NetDriver.licence, NetDriver.tag)
        say("opened", opened + " " + L10n.text(NetDriver.say(.pendingApproval)))
    }
    func download() {
        guard OSGate.driverInstallAllowed(major: OSGate.currentMajor) else {
            send("dl", ["state": "error", "why": OSGate.refusal(major: OSGate.currentMajor)]); return }
        startDownload(name: Package.name, sha: Package.sha256, url: Package.url, efi: nil)
    }
}

extension App {
    func gpuPackage() -> String? {
        let fail: (String) -> String? = { self.send("dl", ["state": "error", "why": $0]); return nil }
        guard let url = GPUPackage.url, !GPUPackage.sha256.isEmpty else {
            // no released package yet: the newest test build, signed by NullMoth (Tester.fetch checks both)
            guard let b = Tester.latest() else { return fail("could not read the AMD/Intel test build list") }
            send("dl", ["state": "start", "name": b.name])
            let got = Tester.fetch(b)
            guard let path = got.path else { return fail(got.why ?? "the test build could not be used") }
            var s = Tester.state(); s["build"] = b.version; s["sha256"] = b.sha256; Tester.save(s)
            gpuPackageSha = b.sha256
            return path
        }
        gpuPackageSha = GPUPackage.sha256
        let dst = support.appendingPathComponent(GPUPackage.name)
        if sha256(dst) == GPUPackage.sha256 { return dst.path }
        send("dl", ["state": "start", "name": GPUPackage.name])
        guard let data = syncGet(url, timeout: 600) else { return fail("the AMD/Intel driver package did not download") }
        do {
            try FileManager.default.createDirectory(at: support, withIntermediateDirectories: true)
            try data.write(to: dst, options: .atomic)
        } catch { return fail(error.localizedDescription) }
        guard sha256(dst) == GPUPackage.sha256 else {
            SoftFail.value("remove the unverified download") { try FileManager.default.removeItem(at: dst) }
            return fail("the AMD/Intel driver package does not match its SHA-256, so it was thrown away") }
        return dst.path
    }
    // "Update the app": the newest 1401 Mac app from the same release, checked against SHA256SUMS.txt, unpacked, checked
    // again (bundle id, the version the release names, a valid signature), then swapped in place by a small script that
    // waits for this app to quit, keeps the old copy as a backup, puts it back if the copy fails, and opens the new one.
    // Users no longer download and reinstall the app by hand for every release.
    func updateApp() {
        let fail: (String) -> Void = { self.send("appupd", ["state": "error", "why": $0]) }
        guard let l = latestApp else { return fail("check for updates first") }
        // An older Liberator is signed too: a release page that names one as the latest must not become an install. The page
        // hides the button for it; this is the check that does not depend on the page.
        guard App.newer(l.version, than: appVersion) else { return fail(L10n.format("Liberator %@ is not newer than this one (%@)", l.version, appVersion)) }
        let alert = NSAlert()
        alert.messageText = L10n.text("Install the official Liberator update?")
        alert.informativeText = L10n.text("The official update replaces this app with the upstream build, which may not include these Chinese translations.")
        alert.addButton(withTitle: L10n.text("Cancel"))
        alert.addButton(withTitle: L10n.text("Install official update"))
        guard alert.runModal() == .alertSecondButtonReturn else { return fail("App update cancelled.") }
        let me = Bundle.main.bundleURL, parent = me.deletingLastPathComponent()
        guard me.pathExtension == "app", FileManager.default.isWritableFile(atPath: parent.path) else {
            return fail("Liberator cannot replace itself in \(parent.path); move it to Applications, or download the new version from the site") }
        let work = support.appendingPathComponent("app-update/\(l.version)")
        SoftFail.value("remove the update scratch folder") { try FileManager.default.removeItem(at: work) }
        do { try FileManager.default.createDirectory(at: work, withIntermediateDirectories: true) } catch { return fail(error.localizedDescription) }
        send("appupd", ["state": "start", "version": l.version])
        func fetch(_ u: URL, mirror: URL?) {
        timedSession(30, resource: 1800).downloadTask(with: u) { loc, resp, err in
            guard err == nil, (resp as? HTTPURLResponse)?.statusCode == 200, let loc else {
                if let m = mirror { return fetch(m, mirror: nil) }
                return fail("the download failed (\(err?.localizedDescription ?? "HTTP \((resp as? HTTPURLResponse)?.statusCode ?? 0)"))") }
            guard sha256(loc) == l.sha else { return fail("the download does not match its SHA-256, so it was thrown away") }
            let zip = work.appendingPathComponent(l.name), out = work.appendingPathComponent("unpacked")
            do { try FileManager.default.moveItem(at: loc, to: zip) } catch { return fail(error.localizedDescription) }
            // The SHA-256 above only proves the download matches what the release page lists; an attacker who controls
            // that page controls both. Refuse to unpack unless a detached Ed25519 signature over the exact zip bytes
            // verifies against the compiled-in NullMoth release key (R2).
            guard let sigURL = l.sig else { return fail("this release is not signed by NullMoth, so it was not installed") }
            guard let sigData = syncGetMirrored(sigURL, timeout: 30), let sigText = String(data: sigData, encoding: .utf8) else {
                return fail("could not download the update's signature, so it was not installed") }
            guard let zipData = try? Data(contentsOf: zip),
                  ReleaseSignature.verifyBound(data: zipData, product: "liberator-mac", version: l.version, signatureBase64: sigText) else {
                return fail("the update's signature is not from NullMoth, so it was not installed") }
            _ = sh("/usr/bin/ditto", ["-x", "-k", zip.path, out.path])
            guard let new = (try? FileManager.default.contentsOfDirectory(at: out, includingPropertiesForKeys: nil))?.first(where: { $0.pathExtension == "app" }),
                  let info = NSDictionary(contentsOf: new.appendingPathComponent("Contents/Info.plist")),
                  info["CFBundleIdentifier"] as? String == "com.nullmoth.liberator",
                  info["CFBundleShortVersionString"] as? String == l.version else { return fail("the download is not the Liberator \(l.version) app") }
            let v = Process(); v.executableURL = URL(fileURLWithPath: "/usr/bin/codesign"); v.arguments = ["--verify", "--deep", new.path]
            v.standardOutput = Pipe(); v.standardError = Pipe()
            guard (try? v.run()) != nil else { return fail("could not check the new app's signature") }
            v.waitUntilExit()
            guard v.terminationStatus == 0 else { return fail("the new app's signature does not verify") }
            let backup = support.appendingPathComponent("app-update/previous.app"), swap = work.appendingPathComponent("swap.sh")
            let script = """
            #!/bin/bash
            pid=$1; old=$2; new=$3; bak=$4
            for i in $(seq 1 120); do kill -0 "$pid" 2>/dev/null || break; sleep 0.5; done
            rm -rf "$bak"; mv "$old" "$bak" || { open "$old"; exit 1; }
            if ditto "$new" "$old"; then xattr -dr com.apple.quarantine "$old" 2>/dev/null; open "$old"
            else rm -rf "$old"; mv "$bak" "$old"; open "$old"; fi
            """
            do { try script.write(to: swap, atomically: true, encoding: .utf8) } catch { return fail(error.localizedDescription) }
            let p = Process(); p.executableURL = URL(fileURLWithPath: "/bin/bash")
            p.arguments = [swap.path, String(getpid()), me.path, new.path, backup.path]
            p.standardInput = FileHandle.nullDevice; p.standardOutput = FileHandle.nullDevice; p.standardError = FileHandle.nullDevice
            guard (try? p.run()) != nil else { return fail("could not start the update") }
            self.send("appupd", ["state": "restarting", "version": l.version])
            DispatchQueue.main.asyncAfter(deadline: .now() + 1) { NSApp.terminate(nil) }
        }.resume()
        }
        fetch(l.url, mirror: mirrorURL(l.url))
    }
    func urlSession(_ s: URLSession, downloadTask t: URLSessionDownloadTask, didWriteData b: Int64, totalBytesWritten w: Int64, totalBytesExpectedToWrite e: Int64) {
        guard pendingDownload?.id == t.taskIdentifier else { return }
        send("dl", ["state": "progress", "done": w, "total": e])
    }
    func urlSession(_ s: URLSession, downloadTask t: URLSessionDownloadTask, didFinishDownloadingTo loc: URL) {
        guard let pending = pendingDownload, pending.id == t.taskIdentifier else { return }
        let plan = pending.plan
        let code = (t.response as? HTTPURLResponse)?.statusCode ?? 0
        guard code == 200 else {
            if retryFromMirror(plan) { return }
            send("dl", ["state": "error", "why": "the server answered HTTP \(code)"]); return }
        processDriverFile(at: loc, plan: plan)
    }
    /// A driver download that GitHub refused or dropped starts again once from the site's copy. The plan (SHA-256,
    /// signature, version checks) is unchanged, so the mirror cannot change what gets installed.
    private func retryFromMirror(_ plan: DownloadPlan) -> Bool {
        guard let m = plan.mirror else { return false }
        var next = plan; next.mirror = nil
        let task = downloadSession.downloadTask(with: m)
        pendingDownload = (task.taskIdentifier, next)
        send("dl", ["state": "start"])
        task.resume()
        return true
    }
    private func processDriverFile(at loc: URL, plan: DownloadPlan) {
        let dst = support.appendingPathComponent(plan.name)
        guard sha256(loc) == plan.sha else { send("dl", ["state": "error", "why": "the download does not match its SHA-256, so it was thrown away"]); return }
        if plan.fromRelease {
            guard let sig = plan.sig, let version = App.releaseDriverVersion(plan.name), let bytes = try? Data(contentsOf: loc),
                  ReleaseSignature.verifyBound(data: bytes, product: "nullmoth-nvidia", version: version, signatureBase64: sig) else {
                send("dl", ["state": "error", "why": "the driver package is not signed by NullMoth, so it was not installed"]); return }
            guard !ReleaseSignature.isDowngrade(version, installed: installedDriverVersion()) else {
                send("dl", ["state": "error", "why": "this driver package is older than the installed driver, so it was not installed"]); return }
        }
        do {
            if FileManager.default.fileExists(atPath: dst.path) {
                _ = try FileManager.default.replaceItemAt(dst, withItemAt: loc)
            } else { try FileManager.default.moveItem(at: loc, to: dst) }
        } catch { send("dl", ["state": "error", "why": error.localizedDescription]); return }
        pendingDownload = nil
        send("dl", ["state": "done", "path": dst.path])
        if let efi = plan.efi {
            run(mode: "install", pkg: dst.path, efi: efi, extra: [], expectedSha: plan.sha)
        }
    }
    func urlSession(_ s: URLSession, task: URLSessionTask, didCompleteWithError e: Error?) {
        guard let pending = pendingDownload, pending.id == task.taskIdentifier else { return }
        pendingDownload = nil
        if let e {
            if retryFromMirror(pending.plan) { return }
            send("dl", ["state": "error", "why": e.localizedDescription]) }
    }
}
