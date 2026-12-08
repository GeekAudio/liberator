// 1401
// Copyright (c) 2026 NullMoth Systems. SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

import Cocoa
import CryptoKit
import IOKit
import Metal
import WebKit
import UniformTypeIdentifiers

extension App {
    func scan() -> [String: Any] { App.scanMac(table) }
    /// The pin of the v3 kit this build carries (Resources/v3-kit.pin), or nil: then this build offers no macOS 27.
    static func goldenGatePin() -> String? {
        guard let u = Bundle.main.url(forResource: "v3-kit", withExtension: "pin") else { return nil }
        return try? String(contentsOf: u, encoding: .utf8)
    }
    static func goldenGateKitState() -> String {
        GoldenGate.kitState(pin: goldenGatePin(), record: try? String(contentsOfFile: GoldenGate.kitRecord, encoding: .utf8), installed: !GoldenGate.kit().isEmpty)
    }
    static func goldenGateKitMB() -> Int { (Int(GoldenGate.pinValue(goldenGatePin() ?? "", "size")) ?? 0) / 1_000_000 }
    static func loadedDriverComponentCount(_ listing: String) -> Int {
        let expected: Set<String> = ["com.nullmoth.NVRM", "com.nullmoth.NVRMFB", "com.nullmoth.NVAccel", "com.nullmoth.NVRMAGDC"]
        let words = Set(listing.split(whereSeparator: { $0.isWhitespace }).map(String.init))
        return expected.intersection(words).count
    }
    // the Intel GPUs WhateverXe 0.8.7 selects a backend for (its docs/device-selection.md); setup checks the same list
    static let xeIds: Set<String> = ["9A40", "9A49", "9A59", "9A60", "9A68", "9A70", "9A78", "9AC0", "9AC9", "9AD9", "9AF8", "46D0", "46D1", "46D2",
        "46D3", "46D4", "4626", "4628", "462A", "46A0", "46A1", "46A2", "46A3", "46A6", "46A8", "46AA", "46B0", "46B1",
        "46B2", "46B3", "46C0", "46C1", "46C2", "46C3", "A720", "A7A0", "A7A8", "A7AA", "A7AB", "A721", "A7A1", "A7A9",
        "A7AC", "A7AD", "4680", "4682", "4688", "468A", "468B", "4690", "4692", "4693", "A780", "A781", "A782", "A783",
        "A788", "A789", "A78A", "A78B"]
    /// The older-card kit (setup --gpukit; driver repo package/<kit>) for a GPU, or "": the same ranges as each kit's installer.
    static func gpuKit(vendor: String, device: String) -> String {
        guard let d = Int(device, radix: 16) else { return "" }
        func r(_ lo: Int, _ hi: Int) -> Bool { d >= lo && d <= hi }
        switch vendor {
        case "1002": return r(0x6780, 0x67BF) || r(0x6800, 0x683F) || r(0x6600, 0x666F) || r(0x6920, 0x693F) || r(0x7300, 0x730F) ? "amdgcn" : ""
        case "10DE": return r(0x0FC0, 0x103F) || r(0x1180, 0x11FF) || r(0x1280, 0x12FF) ? "kepler" : r(0x1340, 0x1D7F) ? "legacyrm" : ""
        case "8086": return intelLegacyIds.contains(device) ? "inteligpu" : ""
        default: return ""
        }
    }
    /// The ids Apple's macOS 12 HD 4000, HD 5000 (Haswell) and Broadwell accelerators match (package/inteligpu installs those).
    static let intelLegacyIds: Set<String> = ["0152", "0156", "0162", "0166", "0412", "0A26", "0A2E", "0D22", "0D26", "0BD1", "0BD2",
        "0BD3", "1602", "1606", "160A", "160B", "160D", "160E", "1612", "1616", "161A", "161B", "161D", "161E", "1622", "1626", "162A",
        "162B", "162D", "162E", "1632", "1636", "163A", "163B", "163D", "163E"]
    static func scanMac(_ table: [String: Any]) -> [String: Any] {
        let ids = table["ids"] as? [String: String] ?? [:], tested = table["tested"] as? [String] ?? []
        let gpus: [[String: Any]] = pciDisplays().map { g in
            let nv = g["vendor"] as? String == "10DE", dev = g["device"] as? String ?? ""
            var r = g
            r["name"] = nv ? (ids[dev] ?? "NVIDIA \(dev)") : ((g["model"] as? String).flatMap { $0.isEmpty ? nil : $0 } ?? "\(g["vendor"]!):\(dev)")
            r["supported"] = nv && ids[dev] != nil; r["tested"] = nv && tested.contains(dev)
            r["xe"] = g["vendor"] as? String == "8086" && App.xeIds.contains(dev.uppercased())
            // Navi 48 (RX 9070 XT / 9070 / 9070 GRE, Radeon AI PRO R9700): the cards AMDRadeonRDNA4 0.4.0 supports; setup checks the same
            r["rdna4"] = g["vendor"] as? String == "1002" && ["7550", "7551", "7590"].contains(dev.uppercased())
            r["gpukit"] = App.gpuKit(vendor: g["vendor"] as? String ?? "", device: dev.uppercased())   // the older-card kit for it (setup --gpukit)
            return r
        }
        let os = ProcessInfo.processInfo.operatingSystemVersion
        let oc = sh("/usr/sbin/nvram", ["4D1FDA02-38C7-4A6A-9CC6-4BCCA8B30102:opencore-version"])
            .split(separator: "\t").dropFirst().first.map { $0.trimmingCharacters(in: .whitespacesAndNewlines) } ?? ""
        let shown = sh("/usr/bin/kmutil", ["showloaded", "--list-only"])
        let kexts = loadedDriverComponentCount(shown)
        // WhateverXe's state for the page's first-start banner: the loaded version, and whether its graphics package (the second
        // step, which gives Metal) is installed; pkgutil only runs when WhateverXe is loaded
        let xeLoaded: String = shown.split(separator: "\n").lazy.compactMap { l -> String? in
            guard let a = l.range(of: "org.b00t0x.WhateverXe ("), let b = l[a.upperBound...].firstIndex(of: ")") else { return nil }
            return String(l[a.upperBound..<b]) }.first ?? ""
        let xePkg = !xeLoaded.isEmpty && sh("/usr/sbin/pkgutil", ["--pkgs"]).split(separator: "\n").contains { $0.hasPrefix("org.b00t0x.WhateverXe.") }
        // itlwm (not AirportItlwm) joins Wi-Fi through its HeliPort app, never the menu bar: 322 of 1,559 Macs that
        // reached the desktop loaded it and reported "no Wi-Fi interface".
        let itlwmNeedsHeliPort = shown.contains("com.zxystd.itlwm ") && !shown.contains("com.zxystd.AirportItlwm")
            && !FileManager.default.fileExists(atPath: "/Applications/HeliPort.app")
        let fm = FileManager.default
        let files = fm.fileExists(atPath: "/Library/GPUBundles/NVMTLDriver.bundle") && fm.fileExists(atPath: "/Library/Extensions/NVRM.kext")
        // the older-card kits already turned on (setup --gpukit writes gpukit-<kit>-efi once its kit is in and its EFI set)
        let gpukitsOn = ["amdgcn", "kepler", "legacyrm", "inteligpu"].filter { fm.fileExists(atPath: "/Library/NullMoth/gpukit-\($0)-efi") || fm.fileExists(atPath: "/Library/NullMoth/gpukit-\($0)-efi.pending") }
        // Code signing (setup --code-signing): NMTrust reports through sysctl whether it is in place in the running kernel,
        // has the installer's file list and has let the driver's files through. "on" = the user switched it on and it is
        // running; "pending" = switched on, waiting for the restart; "broken" = switched on and NMTrust not running.
        // "ready" (the offer to switch it on) is never set here: the macOS 26 driver and its settings are the 1401 app's,
        // and macOS 27, which this app moves the Mac to, starts from the same OpenCore and needs code signing off (setup
        // refuses "on" beside it too). A Mac switched on by 1401 is shown here and can be switched off before the move.
        let nmt = ["routed", "hashes", "allowed"].map { Int(sh("/usr/sbin/sysctl", ["-n", "debug.nmtrust_\($0)"]).trimmingCharacters(in: .whitespacesAndNewlines)) ?? 0 }
        let bootArgs = " " + sh("/usr/sbin/sysctl", ["-n", "kern.bootargs"]).trimmingCharacters(in: .whitespacesAndNewlines) + " "
        let amfiOff = bootArgs.contains(" amfi_get_out_of_my_way=0x1 ") || bootArgs.contains(" amfi=0x80 ")
        let csRecord = fm.fileExists(atPath: "/Library/NullMoth/codesign")
        let codesign: [String: Any] = ["ready": false, "on": csRecord && !amfiOff && nmt[0] == 2, "pending": csRecord && amfiOff,
                                       "broken": csRecord && !amfiOff && nmt[0] != 2, "listed": nmt[1]]
        var arch = "x86_64"
        #if arch(arm64)
        arch = "arm64"
        #endif
        let safe = sh("/usr/sbin/nvram", ["boot-args"]).split(whereSeparator: { $0 == " " || $0 == "\t" || $0 == "\n" }).contains("-nvoff")
        let metal = metalDevices()
        // Why no NVIDIA card shows up, when that is the case. Users on hybrid laptops copy -wegnoegpu / -wegonogpu from
        // laptop guides (it hides every discrete GPU, NVIDIA included), and a disable-gpu property or a dGPU-off SSDT
        // does the same: the card is then on the bus with another class code, or not on the bus at all.
        let hiding = sysctl("kern.bootargs").split(separator: " ").map(String.init)
            .filter { ["-wegnoegpu", "-wegonogpu", "-nvoff", "-wegnoigpu"].contains($0) }
        let yt6801 = NetDriver.offered(pci: pciIds(), major: os.majorVersion)
        let hiddenNvidia = services("IOPCIDevice").compactMap { s -> String? in
            defer { IOObjectRelease(s) }
            guard u32(s, "vendor-id").map({ $0 & 0xffff }) == 0x10DE, let cls = u32(s, "class-code"), cls >> 16 != 0x03,
                  cls >> 16 != 0x04, let d = u32(s, "device-id") else { return nil }
            return String(format: "10DE:%04X", d & 0xffff)
        }
        return ["macos": "\(os.majorVersion).\(os.minorVersion).\(os.patchVersion)", "major": os.majorVersion, "minor": os.minorVersion, "arch": arch,
                "gpus": gpus, "opencore": oc, "kexts": kexts, "xeLoaded": xeLoaded, "xePkg": xePkg, "gpukitsOn": gpukitsOn, "codesign": codesign, "files": files, "metal": metal.names, "metalSource": metal.source,
                "packages": findPackages(), "version": Package.version, "installedDriverVersion": recordedDriverVersion(), "vmdOrRaid": App.hasVmdOrRaid(), "experimentalOn": Experimental.on(record: (try? String(contentsOfFile: "/Library/NullMoth/experimental", encoding: .utf8)) ?? ""), "autologinByApp": FileManager.default.fileExists(atPath: "/private/var/db/.nullmoth-autologin"), "driverOsMajor": recordedDriverOsMajor().map { $0 as Any } ?? NSNull(), "safemode": safe,
                "record": fm.fileExists(atPath: "/Library/NullMoth/state"), "crashes": driverCrashes().map(\.lastPathComponent),
                "translated": sysctl("sysctl.proc_translated") == "1", "gpuHiding": hiding, "hiddenNvidia": hiddenNvidia,
                "hwModel": sysctl("hw.model"), "itlwmNeedsHeliPort": itlwmNeedsHeliPort, "yt6801": yt6801,
                "goldenGate": !GoldenGate.kit().isEmpty || App.goldenGateKitState() != "none",
                "ggKit": App.goldenGateKitState(), "ggKitMB": App.goldenGateKitMB(),
                "ggKeptMB": GoldenGate.keptMB(record: try? String(contentsOfFile: GoldenGate.downloadsRecord, encoding: .utf8)),
                // A Mac Pro (2019) started by Apple's firmware: no OpenCore, and setup puts the driver's boot-args in its
                // NVRAM instead (the same three checks setup makes: no OpenCore, MacPro7,1, Apple's T2 chip).
                "nativeMacPro": oc.isEmpty && sysctl("hw.model") == "MacPro7,1"
                    && sh("/usr/sbin/system_profiler", ["SPiBridgeDataType"]).contains("Apple T2"),
                "profile": { var p = machineProfile(gpus); p["rules"] = Profile.select(rules(), p).ids; return p }()]
    }

    /// Metal device names, listed by nullmoth-metal-devices: this app runs with library validation, which refuses the
    /// ad-hoc signed NVIDIA Metal plugin, so a list taken in this process would leave the card out and the window would
    /// say the driver is not running. Bounded at 10 s. If the helper cannot run, the in-process list is used and
    /// "metalSource" says so in the report.
    static func metalDevices() -> (names: [String], source: String) {
        let p = Process()
        p.executableURL = Bundle.main.resourceURL!.appendingPathComponent("nullmoth-metal-devices")
        let o = Pipe(); p.standardOutput = o; p.standardError = Pipe()
        let done = DispatchSemaphore(value: 0)
        p.terminationHandler = { _ in done.signal() }
        var out = Data()
        let reader = DispatchQueue.global(qos: .userInitiated)
        let read = DispatchGroup()
        do { try p.run() } catch { return (MTLCopyAllDevices().map { $0.name }, "in-process (helper did not start)") }
        reader.async(group: read) { out = o.fileHandleForReading.readDataToEndOfFile() }
        if done.wait(timeout: .now() + 10) == .timedOut {
            p.terminate()
            return (MTLCopyAllDevices().map { $0.name }, "in-process (helper timed out)")
        }
        _ = read.wait(timeout: .now() + 2)
        guard p.terminationStatus == 0 else {
            return (MTLCopyAllDevices().map { $0.name }, "in-process (helper exited \(p.terminationStatus))")
        }
        let names = String(decoding: out, as: UTF8.self).split(separator: "\n").map(String.init).filter { !$0.isEmpty }
        return (names, "helper")
    }

    /// Runs a bundled tool with a time limit; the output and whether it was killed for running too long.
    static func runBounded(_ exe: URL, _ args: [String], seconds: Double) -> (status: Int32, out: Data, timedOut: Bool) {
        let p = Process(); p.executableURL = exe; p.arguments = args
        let o = Pipe(); p.standardOutput = o; p.standardError = Pipe()
        let done = DispatchSemaphore(value: 0); p.terminationHandler = { _ in done.signal() }
        var out = Data(); let read = DispatchGroup()
        do { try p.run() } catch { return (-1, Data(), false) }
        DispatchQueue.global(qos: .userInitiated).async(group: read) { out = o.fileHandleForReading.readDataToEndOfFile() }
        if done.wait(timeout: .now() + seconds) == .timedOut { p.terminate(); _ = read.wait(timeout: .now() + 2); return (-2, out, true) }
        _ = read.wait(timeout: .now() + 2)
        return (p.terminationStatus, out, false)
    }

    /// "Map my GPU" (experimental, opt-in): the measurements made by hand on the developer's RTX 5060, run on this Mac's
    /// GPU so the next driver can be tuned for it. Each test is its own nullmoth-gpumap process with a time limit; nothing
    /// on the Mac is changed. The result is saved as gpu-map-<time>.json in the log folder, and Send logs (which asks
    /// first) uploads it with the logs.
    /// "Let an app use the microphone and camera": the user picks the app, nullmoth-tcc-grant asks tccd for the grant.
    func tccGrant() {
        let panel = NSOpenPanel()
        panel.allowedContentTypes = [.applicationBundle]
        panel.directoryURL = URL(fileURLWithPath: "/Applications")
        panel.prompt = L10n.text("Allow")
        panel.message = L10n.text("Pick the app that should use the microphone, camera and screen recording")
        guard panel.runModal() == .OK, let app = panel.url else { send("tccStatus", ["text": ""]); return }
        DispatchQueue.global(qos: .userInitiated).async {
            let r = App.runBounded(Bundle.main.resourceURL!.appendingPathComponent("nullmoth-tcc-grant"), [app.path], seconds: 20)
            let j = (try? JSONSerialization.jsonObject(with: r.out) as? [String: Any]) ?? [:]
            let name = app.deletingPathExtension().lastPathComponent
            let text: String
            if j["ok"] as? Bool == true {
                let failed = (j["failed"] as? [String] ?? []).map { $0.replacingOccurrences(of: "kTCCService", with: "") }
                text = (failed.isEmpty
                    ? L10n.format("%@ may now use the microphone and camera and record the screen.", name)
                    : L10n.format("%@ may now use the microphone and camera (not: %@).", name, failed.joined(separator: ", ")))
                    + L10n.format(" Quit and reopen %@ if it is running.", name)
            } else {
                // With code signing on, macOS stops this helper (it claims a permission only Apple's programs may have) and
                // asks for the microphone, camera and screen recording itself, as on any Mac: nothing needs granting here.
                let args = " " + sh("/usr/sbin/sysctl", ["-n", "kern.bootargs"]).trimmingCharacters(in: .whitespacesAndNewlines) + " "
                let amfiOn = !args.contains(" amfi_get_out_of_my_way=0x1 ") && !args.contains(" amfi=0x80 ")
                let reason = j["why"] as? String ?? (r.timedOut ? "the helper did not answer" : "macOS refused the change")
                text = (j["why"] == nil && !r.timedOut && amfiOn)
                    ? L10n.format("Not needed on this Mac: code signing is on, so macOS asks for the microphone, camera and screen recording itself when %@ wants them.", name)
                    : L10n.format("Could not allow %@: %@.", name, L10n.text(reason))
            }
            DispatchQueue.main.async { self.send("tccStatus", ["text": text, "ok": j["ok"] as? Bool ?? false]) }
        }
    }

    func mapGPU() {
        DispatchQueue.global(qos: .userInitiated).async {
            let res = Bundle.main.resourceURL!
            var map: [String: Any] = ["kind": "gpu-map", "version": 1,
                                      "app": Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String ?? "?",
                                      "driver": App.recordedDriverVersion(), "macos": ProcessInfo.processInfo.operatingSystemVersionString,
                                      "date": ISO8601DateFormatter().string(from: Date())]
            let tests = ["identity", "correct", "bench", "corpus"]
            for (i, t) in tests.enumerated() {
                DispatchQueue.main.async { self.send("gpumapStatus", ["text": L10n.format("Measuring (%@ of %@): %@...", String(i + 1), String(tests.count + 1), L10n.text(t))]) }
                let r = App.runBounded(res.appendingPathComponent("nullmoth-gpumap"), [t], seconds: 90)
                var entry: [String: Any] = ["exit": Int(r.status), "timedOut": r.timedOut]
                if let j = try? JSONSerialization.jsonObject(with: r.out) as? [String: Any] { entry["result"] = j }
                else { entry["raw"] = String(decoding: r.out.prefix(2000), as: UTF8.self) }
                map[t] = entry
            }
            DispatchQueue.main.async { self.send("gpumapStatus", ["text": "Measuring (5 of 5): displays and driver state..."]) }
            let sp = App.runBounded(URL(fileURLWithPath: "/usr/sbin/system_profiler"), ["SPDisplaysDataType", "-json", "-detailLevel", "mini"], seconds: 60)
            if let j = try? JSONSerialization.jsonObject(with: sp.out) { map["displays"] = j }
            let sc = App.runBounded(URL(fileURLWithPath: "/usr/sbin/sysctl"), ["debug"], seconds: 10)
            map["driverCounters"] = String(decoding: sc.out, as: UTF8.self).split(separator: "\n")
                .filter { $0.hasPrefix("debug.nvaccel") || $0.hasPrefix("debug.nvrm") || $0.hasPrefix("debug.nmx") }.map(String.init)
            map["pci"] = App.scanMac(self.table)["gpus"] ?? []
            let stamp = ISO8601DateFormatter().string(from: Date()).replacingOccurrences(of: ":", with: "-")
            let file = logs.appendingPathComponent("gpu-map-\(stamp).json")
            var ok = false
            if let d = try? JSONSerialization.data(withJSONObject: map, options: [.prettyPrinted, .sortedKeys]) {
                SoftFail.value("create the logs folder") { try FileManager.default.createDirectory(at: logs, withIntermediateDirectories: true) }
                ok = (try? d.write(to: file, options: .atomic)) != nil
            }
            DispatchQueue.main.async {
                self.send("gpumapStatus", ["text": ok ? L10n.format("Done. Saved %@; Send logs uploads it.", file.lastPathComponent) : "Could not save the result.", "done": true])
                if ok { self.sendLogs() }
            }
        }
    }

    static func rules() -> [String: Any] {
        guard let d = try? Data(contentsOf: Bundle.main.resourceURL!.appendingPathComponent("nullmoth-rules.json")),
              let j = try? JSONSerialization.jsonObject(with: d) as? [String: Any] else { return [:] }
        return j
    }
    /// Live properties select per-system rules. Attached Windows profiles are
    /// diagnostic evidence until their identity is bound to this boot configuration.
    static func machineProfile(_ gpus: [[String: Any]]) -> [String: Any] {
        var p: [String: Any] = [:]
        if let nv = gpus.first(where: { $0["vendor"] as? String == "10DE" }), let dev = nv["device"] as? String {
            p["gpu_id"] = dev.uppercased(); p["arch"] = Profile.arch(dev)
        }
        let vendor = sysctl("machdep.cpu.vendor")
        p["cpu_vendor"] = vendor.contains("AMD") ? "amd" : vendor.contains("Intel") ? "intel" : vendor
        p["cpu"] = sysctl("machdep.cpu.brand_string")
        let bat = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("AppleSmartBattery"))
        var installed: Bool? = nil
        if bat != 0 {
            if let value = prop(bat, "BatteryInstalled") as? NSNumber, CFGetTypeID(value) == CFBooleanGetTypeID() {
                installed = value.boolValue
            }
            IOObjectRelease(bat)
        }
        Profile.attachChassisEvidence(servicePresent: bat != 0, batteryInstalled: installed, to: &p)
        p["egpu"] = Profile.nvidiaBehindThunderbolt()
        p["macos_major"] = ProcessInfo.processInfo.operatingSystemVersion.majorVersion
        p["gpu_candidates"] = gpus
        p["gpu_rule_selection"] = gpus.filter { $0["vendor"] as? String == "10DE" }.count > 1 ? "first_registry_device_multiple_present" : "single_registry_device"
        var windowsProfiles: [[String: Any]] = []
        for v in ((try? FileManager.default.contentsOfDirectory(atPath: "/Volumes")) ?? []).sorted() {
            if let d = try? Data(contentsOf: URL(fileURLWithPath: "/Volumes/\(v)/NullMoth/system-profile.json")),
               let j = try? JSONSerialization.jsonObject(with: d) as? [String: Any] {
                windowsProfiles.append(j)
            }
        }
        Profile.attachWindowsDiagnostics(windowsProfiles, to: &p)
        return p
    }

    static func findPackages() -> [[String: String]] {
        let fm = FileManager.default
        var c = ((try? fm.contentsOfDirectory(atPath: "/Volumes")) ?? []).map { URL(fileURLWithPath: "/Volumes/\($0)/NullMoth/\(Package.name)") }
        c.append(fm.urls(for: .downloadsDirectory, in: .userDomainMask)[0].appendingPathComponent(Package.name))
        c.append(support.appendingPathComponent(Package.name))
        return c.filter { fm.fileExists(atPath: $0.path) }.map { u in
            ["path": u.path, "where": u.path.hasPrefix("/Volumes/") ? "the 1401 stick or disk image" : u.path.contains("/Downloads/") ? "Downloads" : "an earlier download",
             "ok": sha256(u) == Package.sha256 ? "yes" : "no"]
        }
    }

    // "Update driver": the newest driver release, not the version this app was built with. The package is checked against
    // the SHA256SUMS.txt published in the same release and installed by the normal install path (backup, OpenCore checks).
    struct DownloadPlan {
        let name: String
        let sha: String
        let efi: String?
        // A package from the newest release must also carry a NullMoth signature (Ed25519, release key compiled in):
        // its SHA-256 comes from SHA256SUMS.txt in that same release, so whoever can replace the release's files could
        // replace both, and the package runs as root. The package this app was built with is pinned by its compiled-in
        // SHA-256 instead (fromRelease false).
        var fromRelease = false
        var sig: String? = nil
        // the site's copy of the same file, tried once if GitHub refuses or drops the download
        var mirror: URL? = nil
    }
}
