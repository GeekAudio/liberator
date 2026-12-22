// 1401
// Copyright (c) 2026 NullMoth Systems. SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

import Foundation
import CoreGraphics
import CryptoKit
import IOKit
import Metal

// A one-time confirmation that the Mac reached its desktop after a 1401 install. Today nothing tells us whether an
// install actually booted through to a logged-in desktop: a machine that fails silently and one that works both go
// quiet, so a working install is indistinguishable from a dead one. When the user agrees during setup, the first login
// after the install sends one small, redacted summary of what reached the desktop, then takes itself back out. It is
// opt-in, runs at most once per install, and removes its own login item after it sends (or after a few failed tries),
// so nothing is left running - the 2.2 driver carries no other background job. It rides the same login-item mechanism,
// redaction and upload as the AMD/Intel test report (TesterLane).
enum ReachedDesktop {
    static let stateFile = support.appendingPathComponent("reached-desktop.json")
    static let agentLabel = "com.nullmoth.reacheddesktop"
    // The login item that sends it. Only a few starts are tried before it gives up, so a machine that can never reach
    // the site does not keep a dead item forever.
    static let maxTries = 5
    static var agentFile: URL {
        FileManager.default.urls(for: .libraryDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("LaunchAgents/\(agentLabel).plist")
    }

    static func state() -> [String: Any] {
        (try? JSONSerialization.jsonObject(with: Data(contentsOf: stateFile))) as? [String: Any] ?? [:]
    }

    /// False when the state could not be written: the caller decides what that means (a choice not remembered, a counter
    /// that would never reach its limit), instead of the failure vanishing.
    @discardableResult
    static func save(_ s: [String: Any]) -> Bool {
        StateFile.write(s, to: stateFile)
    }

    /// Arms or disarms the one-time report after an install. With consent it writes the login item that runs
    /// `1401 --reached-desktop` once at the next login; without consent it installs nothing and clears anything a
    /// previous install left, so the honest default (the user did not agree) leaves no item and sends nothing.
    /// Returns the reason it could not arm, or nil.
    @discardableResult
    static func arm(consent: Bool) -> String? {
        let fm = FileManager.default
        if !consent { remove(); return nil }
        // The item runs this exact copy of 1401 at login; refuse it when 1401 sits where another user could replace it
        // (the item would then run that user's program in this login session), the same guard the test program uses.
        guard let exe = Bundle.main.executableURL?.resolvingSymlinksInPath() else { return "1401's own path is unknown" }
        var dir = exe.deletingLastPathComponent()
        while dir.path != "/" {
            if let a = try? fm.attributesOfItem(atPath: dir.path), let p = a[.posixPermissions] as? Int, p & 0o002 != 0 {
                return "1401 is in a folder other users can change (\(dir.path)); move it into Applications first"
            }
            dir = dir.deletingLastPathComponent()
        }
        let plist: [String: Any] = ["Label": agentLabel, "ProgramArguments": [exe.path, "--reached-desktop"],
                                    "RunAtLoad": true, "ProcessType": "Background", "LowPriorityIO": true]
        do {
            try fm.createDirectory(at: agentFile.deletingLastPathComponent(), withIntermediateDirectories: true)
            let d = try PropertyListSerialization.data(fromPropertyList: plist, format: .xml, options: 0)
            try d.write(to: agentFile, options: .atomic)
        } catch { return "could not write the login item: \(error.localizedDescription)" }
        guard save(["consent": true, "tries": 0, "armed": ISO8601DateFormatter().string(from: Date())]) else {
            remove()
            return "could not save the report state"
        }
        return nil
    }

    /// Takes the login item back out and forgets its state, so nothing of it is left running or on disk.
    static func remove() {
        _ = sh("/bin/launchctl", ["bootout", "gui/\(getuid())", agentFile.path])
        SoftFail.value("remove the login item file") { try FileManager.default.removeItem(at: agentFile) }
        SoftFail.value("remove the report state file") { try FileManager.default.removeItem(at: stateFile) }
    }

    /// What reached the desktop: the macOS build, the Mac's model and CPU, every display-class PCI device, whether
    /// Metal and the NVIDIA driver came up, 1401's version and OpenCore's, each display's mode, and the SHA-256 of
    /// every installed driver binary. Identities are stripped by `redact` before it leaves, exactly as Send logs does.
    /// The notes begin with a fixed tag so the catalog can find these uploads.
    static func summary() -> String {
        let os = sh("/usr/bin/sw_vers", ["-productVersion"]).trimmingCharacters(in: .whitespacesAndNewlines)
        let build = sh("/usr/bin/sw_vers", ["-buildVersion"]).trimmingCharacters(in: .whitespacesAndNewlines)
        let model = sysctl("hw.model")
        let cpu = sysctl("machdep.cpu.brand_string")
        let gpus = pciDisplays().map { "\($0["vendor"] ?? "?"):\($0["device"] ?? "?") \($0["model"] as? String ?? "")".trimmingCharacters(in: .whitespaces) }
        let metal = MTLCreateSystemDefaultDevice()
        let loaded = sh("/usr/bin/kmutil", ["showloaded", "--list-only"]).split(separator: "\n").contains { $0.contains("com.nullmoth") }
        let oc = sh("/usr/sbin/nvram", ["4D1FDA02-38C7-4A6A-9CC6-4BCCA8B30102:opencore-version"])
            .split(separator: "\t").last.map { $0.trimmingCharacters(in: .whitespacesAndNewlines) } ?? "unknown"
        let app = Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String ?? "?"
        var s = "1401 reached the desktop\n\n"
        s += "macOS \(os) (\(build))\n"
        s += "model: \(model)\n"
        s += "cpu: \(cpu)\n"
        s += "display PCI: \(gpus.isEmpty ? "(none reported)" : gpus.joined(separator: "; "))\n"
        s += "Metal device: \(metal.map { "yes (\($0.name))" } ?? "no")\n"
        s += "NVIDIA driver loaded (com.nullmoth): \(loaded ? "yes" : "no")\n"
        // RDNA 4 cards: say whether the AMDRadeonRDNA4 pieces are on this Mac, so a report with "Metal device: no" shows
        // whether the driver was never installed (no package) or installed and not loading (package but no kext).
        if gpus.contains(where: { ["1002:7550", "1002:7551", "1002:7590"].contains(String($0.prefix(9)).lowercased()) }) {
            let pkg = FileManager.default.fileExists(atPath: "/Library/GPUBundles/AMDRadeonRDNA4MTLDriver.bundle")
            let kx = sh("/usr/bin/kmutil", ["showloaded", "--list-only"]).split(separator: "\n").contains { $0.contains("AMDRadeonRDNA4") }
            s += "AMDRadeonRDNA4: Metal package \(pkg ? "installed" : "not installed"), kext \(kx ? "loaded" : "not loaded")\n"
        }
        s += metalPluginLine(ioreg: sh("/usr/sbin/ioreg", ["-r", "-c", "NVAccel", "-d", "1", "-l", "-w0"])) + "\n"
        s += videoEncodeLine() + "\n"
        s += "1401 Mac \(app)\n"
        s += "OpenCore: \(oc)\n"
        s += "display modes: \(displayModes())\n"
        for line in installedComponents() { s += line + "\n" }
        for line in loadedKextLines() { s += line + "\n" }
        s += "boot guard: " + bootGuardLine() + "\n"
        s += nvrmStateLine() + "\n"
        s += nvrmProbeLine() + "\n"
        s += nvrmDisplayLine(nvrm: sh("/usr/sbin/ioreg", ["-r", "-c", "NVRM", "-lw0"])) + "\n"
        if ProcessInfo.processInfo.operatingSystemVersion.majorVersion >= 27 { s += macos27DisplayLine() + "\n" }
        for line in featureLines() { s += line + "\n" }
        s += displayAdaptersLine() + "\n"
        s += audioHardwareLine() + "\n"
        s += audioFunctionsLine() + "\n"
        s += audioDriverLines()
        s += inputDriversLine() + "\n"
        s += sleepLine() + "\n"
        s += brightnessLine() + "\n"
        return s
    }

    /// Whether each part of the machine came up, one line per part: audio output, Wi-Fi, Bluetooth, the network the
    /// default route uses, keyboards / pointers / touchpads, a battery, and every non-Apple kext the kernel loaded. A
    /// first login that reached the desktop says nothing today about a silent speaker or a dead trackpad; these lines
    /// are what tells a working community driver from one that loaded and did nothing. Facts only: no network names,
    /// no addresses, no paired-device list, and no names of virtual or aggregate audio devices (users name those).
    static func featureLines() -> [String] {
        let profiler = sh("/usr/sbin/system_profiler", ["-json", "-detailLevel", "mini", "SPAudioDataType",
                                                        "SPBluetoothDataType", "SPAirPortDataType", "SPNetworkDataType",
                                                        "SPPowerDataType"])
        let hid = sh("/usr/sbin/ioreg", ["-r", "-c", "IOHIDDevice", "-d", "1", "-a"])
        let loaded = sh("/usr/bin/kmutil", ["showloaded", "--list-only"])
        let route = sh("/sbin/route", ["-n", "get", "default"])
        let pci = shBounded("/usr/sbin/ioreg", ["-r", "-c", "IOPCIDevice", "-d", "1", "-a"])
        let usb = shBounded("/usr/sbin/ioreg", ["-r", "-c", "IOUSBHostDevice", "-d", "1", "-a"])
        return featureLines(profiler: profiler, hid: hid, showloaded: loaded, defaultRoute: route, pci: pci, usb: usb)
    }

    /// Like `sh`, but gives up after `seconds` (the process is terminated and "" returned), so one slow registry or log
    /// query cannot stall the report. The caller reads "" as unknown.
    static func shBounded(_ path: String, _ args: [String], seconds: TimeInterval = 5) -> String {
        let p = Process(); p.executableURL = URL(fileURLWithPath: path); p.arguments = args
        let o = Pipe(); p.standardOutput = o; p.standardError = Pipe()
        let finished = DispatchSemaphore(value: 0)
        p.terminationHandler = { _ in finished.signal() }
        do { try p.run() } catch { return "" }
        var data = Data()
        let reader = DispatchQueue(label: "shBounded.read")
        let read = DispatchSemaphore(value: 0)
        reader.async { data = o.fileHandleForReading.readDataToEndOfFile(); read.signal() }
        if finished.wait(timeout: .now() + seconds) == .timedOut { p.terminate(); _ = read.wait(timeout: .now() + 1); return "" }
        _ = read.wait(timeout: .now() + 2)
        return String(decoding: data, as: UTF8.self)
    }

    /// Plist (`ioreg -a`) text to an array of dictionaries; nil when the tool answered nothing or not a plist.
    static func ioregPlist(_ s: String) -> [[String: Any]]? {
        guard !s.isEmpty, let d = s.data(using: .utf8) else { return nil }
        return (try? PropertyListSerialization.propertyList(from: d, format: nil)) as? [[String: Any]]
    }

    /// PCI properties are little-endian data; a value may also arrive as a number.
    static func le32(_ v: Any?) -> UInt32? {
        if let n = v as? Int { return UInt32(truncatingIfNeeded: n) }
        guard let d = v as? Data, !d.isEmpty else { return nil }
        return d.prefix(4).enumerated().reduce(UInt32(0)) { $0 | UInt32($1.element) << (8 * UInt32($1.offset)) }
    }

    /// The radios the hardware has, read from the registry instead of the system profiler (which lists nothing when no
    /// Wi-Fi interface came up): PCI network-other (0x0280) functions are Wi-Fi, PCI 0x0d11 and USB wireless-controller
    /// devices (class E0, subclass 1, protocol 1) are Bluetooth. Wi-Fi ids are "vendor:device/subvendor:subdevice",
    /// Bluetooth PCI the same, Bluetooth USB "vendor:product". nil = the registry answered nothing (unknown).
    static func radioIds(pci: String, usb: String) -> (wifi: [String], bluetooth: [String])? {
        guard let devs = ioregPlist(pci) else { return nil }
        var wifi: [String] = [], bt: [String] = []
        for d in devs {
            let cls = (le32(d["class-code"]) ?? 0) >> 8
            guard cls == 0x0280 || cls == 0x0d11 else { continue }
            var id = String(format: "%04X:%04X", le32(d["vendor-id"]) ?? 0, le32(d["device-id"]) ?? 0)
            if let sv = le32(d["subsystem-vendor-id"]), let sd = le32(d["subsystem-id"]) { id += String(format: "/%04X:%04X", sv, sd) }
            if cls == 0x0280 { wifi.append(id) } else { bt.append(id) }
        }
        for d in ioregPlist(usb) ?? [] {
            guard (d["bDeviceClass"] as? Int) == 0xE0, (d["bDeviceSubClass"] as? Int) == 1, (d["bDeviceProtocol"] as? Int) == 1,
                  let v = d["idVendor"] as? Int, let p = d["idProduct"] as? Int else { continue }
            bt.append(String(format: "%04x:%04x", v, p))
        }
        return (Array(Set(wifi)).sorted(), Array(Set(bt)).sorted())
    }

    static func featureLines(profiler: String, hid: String, showloaded: String, defaultRoute: String,
                             pci: String = "", usb: String = "",
                             pkgs: () -> String = { sh("/usr/sbin/pkgutil", ["--pkgs"]) }) -> [String] {
        let radios = radioIds(pci: pci, usb: usb)
        func idsSuffix(_ ids: [String]?, _ key: String) -> String {
            guard let ids = ids else { return " \(key)=unknown" }
            return " \(key)=" + (ids.isEmpty ? "none" : ids.joined(separator: "/"))
        }
        var lines: [String] = []
        let sp = (try? JSONSerialization.jsonObject(with: Data(profiler.utf8))) as? [String: Any]
        func section(_ name: String) -> [[String: Any]]? { sp?[name] as? [[String: Any]] }

        if let audio = section("SPAudioDataType") {
            let items = audio.flatMap { ($0["_items"] as? [[String: Any]]) ?? [] }
            let outputs = items.filter { $0["coreaudio_device_output"] != nil
                && ($0["coreaudio_device_transport"] as? String) != "coreaudio_device_type_virtual"
                && ($0["coreaudio_device_transport"] as? String) != "coreaudio_device_type_aggregate" }
            let names = outputs.compactMap { ($0["_name"] as? String).map { String($0.prefix(40)) } }
            let hasDefault = items.contains { ($0["coreaudio_default_audio_output_device"] as? String) == "spaudio_yes" }
            lines.append(outputs.isEmpty ? "audio: NO output device"
                         : "audio: \(outputs.count) output device(s): \(Array(Set(names)).sorted().joined(separator: "; "))"
                           + (hasDefault ? "" : " (no default output)"))
        } else { lines.append("audio: unknown") }

        if let air = section("SPAirPortDataType") {
            let ifs = air.flatMap { ($0["spairport_airport_interfaces"] as? [[String: Any]]) ?? [] }
                .filter { $0["spairport_wireless_card_type"] != nil }
            let wifiLine = ifs.isEmpty ? "wifi: no Wi-Fi interface" : "wifi: " + ifs.map { i -> String in
                let status = ((i["spairport_status_information"] as? String) ?? "unknown").replacingOccurrences(of: "spairport_status_", with: "")
                let card = ((i["spairport_wireless_card_type"] as? String) ?? "").replacingOccurrences(of: "spairport_wireless_card_type_", with: "")
                return "\(status) (\(card))"
            }.joined(separator: "; ")
            lines.append(wifiLine + idsSuffix(radios?.wifi, "ids"))
        } else { lines.append(radios.map { "wifi: unknown" + idsSuffix($0.wifi, "ids") } ?? "wifi: unknown") }

        if let bt = section("SPBluetoothDataType") {
            let c = bt.compactMap { $0["controller_properties"] as? [String: Any] }.first
            if let c = c {
                let state = ((c["controller_state"] as? String) ?? "unknown").replacingOccurrences(of: "attrib_", with: "")
                lines.append("bluetooth: \(state) (\(c["controller_chipset"] as? String ?? "?"), \(c["controller_transport"] as? String ?? "?"))"
                             + idsSuffix(radios?.bluetooth, "id"))
            } else { lines.append("bluetooth: NO controller" + idsSuffix(radios?.bluetooth, "id")) }
        } else { lines.append(radios.map { "bluetooth: unknown" + idsSuffix($0.bluetooth, "id") } ?? "bluetooth: unknown") }

        if let net = section("SPNetworkDataType") {
            let iface = defaultRoute.split(separator: "\n").compactMap { l -> String? in
                let t = l.trimmingCharacters(in: .whitespaces)
                return t.hasPrefix("interface:") ? String(t.dropFirst("interface:".count)).trimmingCharacters(in: .whitespaces) : nil
            }.first
            let kind = net.first { ($0["interface"] as? String) == iface }
                .map { (($0["hardware"] as? String) ?? ($0["type"] as? String) ?? "?") == "AirPort" ? "Wi-Fi" : (($0["hardware"] as? String) ?? ($0["type"] as? String) ?? "?") }
            let ethernet = net.filter { ($0["hardware"] as? String) == "Ethernet" && ($0["interface"] as? String)?.hasPrefix("en") == true }.count
            lines.append("network: default route via \(iface == nil ? "none" : (kind ?? "other")); \(ethernet) Ethernet interface(s)")
        } else { lines.append("network: unknown") }

        if let data = hid.data(using: .utf8), !hid.isEmpty,
           let devs = (try? PropertyListSerialization.propertyList(from: data, format: nil)) as? [[String: Any]] {
            func usage(_ d: [String: Any]) -> (Int, Int) { ((d["PrimaryUsagePage"] as? Int) ?? 0, (d["PrimaryUsage"] as? Int) ?? 0) }
            let keyboards = devs.filter { usage($0) == (1, 6) }.count
            // VoodooInput's Magic Trackpad 2 simulator presents as a mouse (1, 2), never (13, 5), so it is counted as a
            // touchpad here and not as a pointer
            func isVoodooTrackpad(_ d: [String: Any]) -> Bool {
                ((d["SerialNumber"] as? String) ?? "").contains("Voodoo Magic Trackpad 2 Simulator")
            }
            let voodoo = devs.filter(isVoodooTrackpad).count
            let pointers = devs.filter { usage($0) == (1, 2) && !isVoodooTrackpad($0) }.count
            let touchpads = devs.filter { usage($0) == (13, 5) }.count + voodoo
            let transports = Dictionary(grouping: devs.compactMap { $0["Transport"] as? String }, by: { $0 }).mapValues { $0.count }
            lines.append("input: \(keyboards) keyboard(s), \(pointers) pointer(s), \(touchpads) touchpad(s)"
                         + (transports.isEmpty ? "" : " (" + transports.keys.sorted().map { "\($0) \(transports[$0]!)" }.joined(separator: ", ") + ")")
                         + (voodoo > 0 ? " [voodoo trackpad \(voodoo)]" : ""))
        } else { lines.append("input: unknown") }

        if let power = section("SPPowerDataType") {
            // Cycle count and health come from the profiler's battery health block when it has one (real Macs do; whether a
            // Voodoo SMC exposes the keys is UNVERIFIED). Each part is added only when present, so a machine without
            // them keeps the plain "present" line.
            let health = power.compactMap { $0["sppower_battery_health_info"] as? [String: Any] }.first
            let cycles = (health?["sppower_battery_cycle_count"] as? Int).map { ", cycles \($0)" } ?? ""
            let cap = (health?["sppower_battery_health_maximum_capacity"] as? String).map { raw in ", health " + String(raw.filter { ch in "0123456789%".contains(ch) }) } ?? ""
            lines.append("battery: " + (power.contains { $0["sppower_battery_charge_info"] != nil } ? "present" + cycles + cap : "none"))
        } else { lines.append("battery: unknown") }

        // "... com.vendor.Name (1.2.3) UUID ..." per loaded kext; Apple's own are left out
        var third: [String] = []
        for line in showloaded.split(separator: "\n") {
            let words = line.split(separator: " ")
            for (i, w) in words.enumerated() where w.contains(".") && i + 1 < words.count && words[i + 1].hasPrefix("(") {
                if !w.hasPrefix("com.apple.") { third.append("\(w) \(words[i + 1])") }
                break
            }
        }
        lines.append("third-party kexts loaded: " + (third.isEmpty ? (showloaded.isEmpty ? "unknown" : "none") : third.sorted().joined(separator: ", ")))
        // WhateverXe (Intel Xe) gives Metal only after its graphics package is installed on a second run; 18 of 72 iGPU-only
        // reports with WhateverXe 0.8 loaded showed no Metal and nothing said whether that package was there.
        if third.contains(where: { $0.hasPrefix("org.b00t0x.WhateverXe ") }) {
            let xe = pkgs().split(separator: "\n").filter { $0.hasPrefix("org.b00t0x.WhateverXe.") }
            lines.append("WhateverXe graphics package: " + (xe.isEmpty ? "not installed" : "installed (" + xe.joined(separator: ", ") + ")"))
        }
        return lines
    }

    /// The boot guard's counters and the boot arguments, so a "driver loaded: no" says whether the driver switched
    /// itself off after starts that never lit a display, or was never asked to load (-nvoff, nv_disable).
    /// macOS 27 only: whether NVRM's display bring-up came up ("up") or failed ("go(2) failed", which leaves the screen
    /// on the boot console about one start in three), how many heads NVAccel published, and the start guard, which on 27
    /// lives under NullMoth's own NVRAM namespace.
    static func macos27DisplayLine() -> String {
        let nv = sh("/usr/sbin/nvram", ["7C436110-AB2A-4BBB-A880-FE41995C9F82:nullmoth-nv-starts"])
        return macos27DisplayLine(ioreg: sh("/usr/sbin/ioreg", ["-c", "NVRM", "-lw0"]),
                                  heads: sysctl("debug.nvaccel_heads_published"),
                                  starts: nv.split(separator: "\t").dropFirst().joined(separator: "\t"))
    }
    static func macos27DisplayLine(ioreg: String, heads: String, starts: String) -> String {
        var autogo = "absent (NVRM not in the registry)"
        if ioreg.contains("<class NVRM,") { autogo = "not reported" }
        for line in ioreg.split(separator: "\n") where line.contains("\"nvrm-autogo\" = \"") {
            let parts = line.components(separatedBy: "\"nvrm-autogo\" = \"")
            if parts.count > 1, let value = parts[1].split(separator: "\"", omittingEmptySubsequences: false).first { autogo = String(value) }
            break
        }
        let h = heads.trimmingCharacters(in: .whitespacesAndNewlines), g = starts.trimmingCharacters(in: .whitespacesAndNewlines)
        return "macOS 27 display: autogo \(autogo), heads \(h.isEmpty ? "unknown" : h), nv-starts \(g.isEmpty ? "(unset)" : g)"
    }

    /// Every macOS: how far NVRM's start got when the note was written. 170 first-login notes on 2.3-2.7 showed the card as
    /// "10DE:xxxx" with no name; the name is what NVRM publishes as "model" once it has matched and started, and a
    /// healthy RTX 2060 names itself while the failing ones did not, so the note alone could not say whether NVRM never
    /// claimed the card, was still holding the boot for its settle, or had started and published nothing. These four
    /// registry facts decide it: the card claimed ("nvrm-claimed" on the PCI device), NVRM's auto-go and boot hold
    /// states, and whether a model string was published.
    static func nvrmStateLine() -> String {
        return nvrmStateLine(nvrm: sh("/usr/sbin/ioreg", ["-r", "-c", "NVRM", "-lw0"]),
                             pci: sh("/usr/sbin/ioreg", ["-r", "-c", "IOPCIDevice", "-lw0"]))
    }
    static func nvrmStateLine(nvrm: String, pci: String) -> String {
        func value(_ text: String, _ key: String) -> String? {
            for line in text.split(separator: "\n") where line.contains("\"\(key)\" = ") {
                var v = line.components(separatedBy: "\"\(key)\" = ")[1].trimmingCharacters(in: .whitespaces)
                if v.hasPrefix("\""), let end = v.dropFirst().firstIndex(of: "\"") { v = String(v[v.index(after: v.startIndex)..<end]) }
                return v
            }
            return nil
        }
        // Only NVIDIA display-class devices: "nvrm-claimed" and "model" are read from the entries that carry vendor 0x10de.
        var claimed = 0, named = 0, cards = 0
        var bar: [String] = []     // the BAR window facts the kext publishes on the first card (absent when it is not running)
        for entry in pci.components(separatedBy: "+-o ").dropFirst() where entry.contains("\"vendor-id\" = <de100000>")
            && (entry.contains("\"class-code\" = <00000300>") || entry.contains("\"class-code\" = <00800300>") || entry.contains("\"class-code\" = <00020300>")) {
            cards += 1
            if cards == 1 {
                if let b = value(entry, "nvrm-bar1-mb") {
                    bar.append("BAR1 \(b) MB" + (value(entry, "nvrm-bar1-firmware-mb").map { " (firmware \($0) MB)" } ?? ""))
                }
                if let r = value(entry, "nvrm-rebar") { bar.append("Resizable BAR \(r)") }
                if let a = value(entry, "nvrm-above-4g") { bar.append("Above 4G \(a)") }
            }
            if value(entry, "nvrm-claimed") == "Yes" { claimed += 1 }
            if value(entry, "model") != nil { named += 1 }
        }
        let present = nvrm.contains("<class NVRM,")
        let autogo = present ? (value(nvrm, "nvrm-autogo") ?? "not reported") : "-"
        let hold = present ? (value(nvrm, "nvrm-boot-hold") ?? "not reported") : "-"
        return "NVRM state: \(present ? "started" : "not in the registry"), NVIDIA cards \(cards), claimed \(claimed), "
            + "model published \(named), autogo \(autogo), boot hold \(hold)" + (bar.isEmpty ? "" : "; " + bar.joined(separator: ", "))
    }

    /// What NVRM decided about each NVIDIA card (the "nvrm-probe" property NVRM 3.3 leaves on the card's PCI entry):
    /// accepted, started, refused by NVIDIA's RM, driver off, or a start that stopped part way. 642 reports on 3.x had NVRM
    /// loaded and the card unclaimed with nothing saying why. A card with no verdict was never offered to NVRM at all
    /// (another driver holds it, or an older NVRM that does not record one).
    static func nvrmProbeLine() -> String {
        return nvrmProbeLine(pci: sh("/usr/sbin/ioreg", ["-r", "-c", "IOPCIDevice", "-lw0"]))
    }
    static func nvrmProbeLine(pci: String) -> String {
        var verdicts: [String] = []
        for entry in pci.components(separatedBy: "+-o ").dropFirst() where entry.contains("\"vendor-id\" = <de100000>")
            && (entry.contains("\"class-code\" = <00000300>") || entry.contains("\"class-code\" = <00800300>") || entry.contains("\"class-code\" = <00020300>")) {
            var verdict = "no verdict (never offered to NVRM, or an NVRM older than 3.3)"
            for line in entry.split(separator: "\n") where line.contains("\"nvrm-probe\" = \"") {
                let v = line.components(separatedBy: "\"nvrm-probe\" = \"")[1]
                verdict = String(v.prefix(while: { $0 != "\"" }))
            }
            verdicts.append(verdict)
        }
        return "NVRM probe: " + (verdicts.isEmpty ? "no NVIDIA display device" : verdicts.enumerated().map { "card \($0.offset + 1) \($0.element)" }.joined(separator: "; "))
    }

    /// NVRM's display bring-up result ("nvrm-display": heads published, accelerator, AGDC, K5, IOP), so a "boot hold
    /// display PARTIAL" (Metal withheld) names the piece that did not arm. Two RTX 2060 reports on 3.x were PARTIAL
    /// with nothing saying which.
    static func nvrmDisplayLine(nvrm: String) -> String {
        guard nvrm.contains("<class NVRM,") else { return "NVRM display: -" }
        for line in nvrm.split(separator: "\n") where line.contains("\"nvrm-display\" = \"") {
            let v = line.components(separatedBy: "\"nvrm-display\" = \"")[1]
            return "NVRM display: " + String(v.prefix(while: { $0 != "\"" }))
        }
        return "NVRM display: not reported"
    }

    /// Whether the NVIDIA accelerator offers its Metal plugin at report time. On a laptop whose panel is on the other GPU
    /// the accelerator withholds MetalPluginName until its headless check puts it back; with the name there and still no
    /// Metal device, macOS refused the plugin itself. ~220 hybrid laptops reported "Metal device: no" with the driver
    /// loaded and nothing that split those two cases (W2.3).
    static func metalPluginLine(ioreg: String) -> String {
        guard ioreg.contains("<class NVAccel,") else { return "NVIDIA Metal plugin offered: no accelerator" }
        let named = ioreg.split(separator: "\n").contains { $0.contains("\"MetalPluginName\" = ") }
        return "NVIDIA Metal plugin offered: " + (named ? "yes (MetalPluginName set)" : "no (MetalPluginName withheld)")
    }

    /// Whether screen recording and streaming get a hardware video encoder. Read after the Metal device exists, so the
    /// driver plugin has registered its encoders in this process. Without one, macOS encodes on the CPU and recording or
    /// streaming lags (a GTX 1650 report, 12-05). Codec, hardware or not, and the encoder's own name only.
    static func videoEncodeLine() -> String {
        typealias ListFn = @convention(c) (CFDictionary?, UnsafeMutablePointer<Unmanaged<CFArray>?>) -> OSStatus
        guard let vt = dlopen("/System/Library/Frameworks/VideoToolbox.framework/VideoToolbox", RTLD_LAZY),
              let sym = dlsym(vt, "VTCopyVideoEncoderList") else { return "video encode: unknown (no VideoToolbox)" }
        var out: Unmanaged<CFArray>?
        let st = unsafeBitCast(sym, to: ListFn.self)(nil, &out)
        guard st == 0, let list = out?.takeRetainedValue() as? [[String: Any]] else { return "video encode: unknown (VideoToolbox \(st))" }
        return videoEncodeLine(encoders: list)
    }

    static func videoEncodeLine(encoders: [[String: Any]]) -> String {
        func fourcc(_ v: Any?) -> UInt32 { (v as? NSNumber)?.uint32Value ?? 0 }
        func part(_ label: String, _ code: UInt32) -> String {
            let mine = encoders.filter { fourcc($0["CodecType"]) == code }
            if let hw = mine.first(where: { ($0["IsHardwareAccelerated"] as? Bool) == true }) {
                let name = (hw["EncoderName"] as? String ?? hw["DisplayName"] as? String ?? "?")
                    .replacingOccurrences(of: "\n", with: " ")
                return "\(label) hardware (\(name.prefix(80)))"
            }
            return mine.isEmpty ? "\(label) none" : "\(label) software only"
        }
        return "video encode: " + part("H.264", 0x6176_6331) + "; " + part("HEVC", 0x6876_6331)   // 'avc1', 'hvc1'
    }

    static func bootGuardLine() -> String {
        func nv(_ name: String) -> String {
            let out = sh("/usr/sbin/nvram", [name])
            let value = out.split(separator: "\t").dropFirst().joined(separator: "\t").trimmingCharacters(in: .whitespacesAndNewlines)
            return value.isEmpty ? "(unset)" : value
        }
        return "nv-starts \(nv("nullmoth-nv-starts")), nv-ok \(nv("nullmoth-nv-ok")), boot-args \(nv("boot-args"))"
    }

    /// What the kernel actually loaded, next to what is installed on disk. A kernel collection built by an earlier
    /// install can still hold the previous kext while the files on disk are the new ones; a machine then reports the
    /// new version while running the old driver. The report names both versions and says STALE when they differ.
    static let kextNames = ["NVRM", "NVRMFB", "NVAccel", "NVRMAGDC"]
    static func loadedKextLines() -> [String] {
        let shown = sh("/usr/bin/kmutil", ["showloaded", "--list-only"])
        return loadedKextLines(showloaded: shown) { name in
            let plist = "/Library/Extensions/\(name).kext/Contents/Info.plist"
            return (NSDictionary(contentsOfFile: plist)?["CFBundleVersion"] as? String)
        }
    }
    /// `kmutil showloaded --list-only` prints one line per kext: "... com.nullmoth.NVRM (2.3.4) <uuid> ...".
    static func loadedKextLines(showloaded: String, installedVersion: (String) -> String?) -> [String] {
        return kextNames.map { name in
            let id = "com.nullmoth.\(name) ("
            let loaded = showloaded.split(separator: "\n").lazy.compactMap { line -> String? in
                guard let open = line.range(of: id), let close = line[open.upperBound...].firstIndex(of: ")") else { return nil }
                return String(line[open.upperBound..<close])
            }.first
            let installed = installedVersion(name)
            var l = "loaded \(name): \(loaded ?? "(not loaded)")"
            if let i = installed { l += ", installed \(i)" }
            if let lv = loaded, let i = installed, lv != i { l += " STALE (the kernel runs a different build than the one on disk)" }
            return l
        }
    }

    /// The installed driver binaries by name, as the release gate counts them: a "reached desktop" on a macOS major is
    /// a boot receipt only for the exact kernel binaries that ran, so each line carries the SHA-256 of the installed
    /// file (or says it is not there), and the recorded driver version rides along. One line per component.
    static let components: [(String, String)] = [
        ("NVRM", "/Library/Extensions/NVRM.kext/Contents/MacOS/NVRM"),
        ("NVAccel", "/Library/Extensions/NVAccel.kext/Contents/MacOS/NVAccel"),
        ("NVRMFB", "/Library/Extensions/NVRMFB.kext/Contents/MacOS/NVRMFB"),
        ("NVRMAGDC", "/Library/Extensions/NVRMAGDC.kext/Contents/MacOS/NVRMAGDC"),
        ("NVMTLDriver", "/Library/GPUBundles/NVMTLDriver.bundle/Contents/MacOS/NVMTLDriver"),
    ]
    static func installedComponents() -> [String] {
        var lines = components.map { name, path in "installed \(name): \(sha256(URL(fileURLWithPath: path)) ?? "(not present)")" }
        let version = (try? String(contentsOfFile: "/Library/NullMoth/driver-version", encoding: .utf8))?
            .trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        lines.append("driver-version: \(version.isEmpty ? "(not present)" : String(version.prefix(40)))")
        return lines
    }

    /// Every active display's pixel size and refresh rate ("2560x1440 @ 165 Hz"), so lag reports can be split by
    /// refresh rate. A rate the display does not report (some TVs and virtual displays) is written as unknown.
    static func displayModes() -> String {
        var count: UInt32 = 0
        var ids = [CGDirectDisplayID](repeating: 0, count: 16)
        guard CGGetActiveDisplayList(UInt32(ids.count), &ids, &count) == .success, count > 0 else { return "(no active display)" }
        let modes = ids.prefix(Int(count)).compactMap { id -> String? in
            guard let m = CGDisplayCopyDisplayMode(id) else { return nil }
            let hz = m.refreshRate > 0 ? String(format: "%g Hz", m.refreshRate) : "unknown Hz"
            return "\(m.pixelWidth)x\(m.pixelHeight) @ \(hz)"
        }
        return modes.isEmpty ? "(no mode reported)" : modes.joined(separator: "; ")
    }

    /// Sends the one-time confirmation. Does nothing unless the user agreed and it has not already been sent. On a
    /// success it removes its own login item; on a failed send it counts the try and gives up (also removing the item)
    /// after a few starts, so a machine that can never reach the site is not left running it start after start.
    static func report() -> Int32 {
        let s = state()
        guard (s["consent"] as? Bool) == true, (s["sent"] as? Bool) != true else { return 0 }
        // A laptop whose NVIDIA card drives no display (the panel is on the integrated GPU) gets its Metal device from
        // the driver's headless check, 60 s after the accelerator starts. A login sooner than that read
        // "Metal device: no" on healthy GTX 1650 and RTX 4060 laptops, so the summary is taken once that check is due.
        let settle = 150 - ProcessInfo.processInfo.systemUptime
        if settle > 0 { Thread.sleep(forTimeInterval: settle) }
        let text = summary()
        let signs = failureSigns(text)
        if !signs.isEmpty { return advance(sent: reportFailure(text, signs: signs)) }
        let body = Data(redact(text).utf8)
        let sha = SHA256.hash(data: body).map { String(format: "%02x", $0) }.joined()
        var req = URLRequest(url: URL(string: "https://nullmothsystems.com/api/upload")!, timeoutInterval: 60)
        req.httpMethod = "POST"; req.httpBody = body
        req.setValue("application/octet-stream", forHTTPHeaderField: "Content-Type")
        req.setValue("reached-desktop.txt", forHTTPHeaderField: "X-File-Name")
        // the fixed "reached desktop" tag leads the notes so the catalog classifies these as a success, not a Mac log
        let notes = "reached desktop; 1401 Mac \(Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String ?? "?") (first login after install)"
        if let meta = uploadMetaHeader(notes: notes, batch: newUploadBatch()) { req.setValue(meta, forHTTPHeaderField: "X-Meta") }
        req.setValue(sha, forHTTPHeaderField: "X-Content-SHA256")
        return advance(sent: uploadWithRetry(req, sha: sha).0 != nil)
    }

    /// Why this login is not a clean success, from the summary's own lines: no Metal device, the driver not loaded, or
    /// an installed component missing. Empty means the driver came up and the one short text is enough. 12 of 129
    /// first-login reports on 2.3.x said "Metal device: no" or "driver loaded: no" and carried nothing else, so a plugin
    /// the system refused could not be told from a framebuffer that never came up.
    static func failureSigns(_ summary: String) -> [String] {
        var signs: [String] = []
        for line in summary.split(separator: "\n") {
            // -nvoff parks the driver on purpose (the macOS update preparation, or typed in after a black screen). 10 of 34
            // "no Metal device" reports on 2.7 were that, filed like a broken install; naming it first splits them out.
            if line.contains("boot-args"), line.split(whereSeparator: { $0 == " " || $0 == "\t" }).contains("-nvoff") {
                signs.append("parked by -nvoff")
            }
            if line.hasPrefix("Metal device: no") { signs.append("no Metal device") }
            if line.hasPrefix("macOS 27 display: autogo go(2) failed") { signs.append("display go(2) failed") }
            if line.hasPrefix("NVIDIA driver loaded (com.nullmoth): no") { signs.append("driver not loaded") }
            // the kernel still runs an older driver than the one on disk: a GTX 1650 SUPER reported the new app version
            // while an old NVRM ran with no framebuffer driver loaded at all, and its first-login report sent no logs
            if line.hasPrefix("loaded "), line.contains(" STALE ") {
                signs.append(String(line.dropFirst("loaded ".count).prefix { $0 != ":" }) + " stale")
            }
            if line.hasPrefix("installed "), line.hasSuffix(": (not present)") {
                signs.append(String(line.dropFirst("installed ".count).prefix { $0 != ":" }) + " missing")
            }
        }
        return signs
    }

    /// The files Send logs collects for the driver, as the first-login report attaches them when the driver did not
    /// come up. Everything else the full collection gathers (EFI partitions, panics, display and NPU logs) needs root
    /// and is not part of this report.
    static let driverFiles = ["driver-state.txt", "driver-kernel-log.txt", "driver-plugin-log.txt", "driver-crash-window.txt",
                              // written only on macOS 27 and later (the collector's read-only bring-up state and logs)
                              "macos27-state.txt", "macos27-bringup-logs.txt"]
    /// The collector, replaceable by a test: runs the driver scope of the collection into dir and returns its warnings.
    static var driverCollector: (URL) -> [String] = { dir in collectDriverLogs(into: dir) }

    /// The driver files for this report, collected only when the summary shows a failure; a clean summary collects
    /// nothing and returns no files. The WindowServer crash reports since boot ride along by their collected names.
    static func attachments(for summary: String, into dir: URL) -> (files: [URL], warnings: [String]) {
        guard !failureSigns(summary).isEmpty else { return ([], []) }
        let warnings = driverCollector(dir)
        let present = ((try? FileManager.default.contentsOfDirectory(at: dir, includingPropertiesForKeys: nil)) ?? [])
            .filter { driverFiles.contains($0.lastPathComponent) || ($0.lastPathComponent.hasPrefix("macos-WindowServer") && $0.pathExtension == "ips") }
            .sorted { $0.lastPathComponent < $1.lastPathComponent }
        return (present, warnings)
    }

    /// A first login where the driver did not come up: the summary and the driver files go up as one batch through the
    /// same queue and redaction as Send logs (uploadReports). True when the summary itself reached the site.
    static func reportFailure(_ text: String, signs: [String]) -> Bool {
        let dir: URL, summaryFile: URL
        do {
            dir = try SavedReports.session(in: logs.appendingPathComponent("Reports"))
            summaryFile = try SavedReports.create(Data(text.utf8), in: dir, name: "reached-desktop.txt")
        } catch {
            print("reached-desktop report: could not save the report locally (\(error.localizedDescription))")
            return false
        }
        let gathered = attachments(for: text, into: dir)
        if !gathered.warnings.isEmpty {
            SoftFail.value("write collection-errors.txt") { try SavedReports.create(Data(gathered.warnings.joined(separator: "\n").utf8), in: dir, name: "collection-errors.txt") }
        }
        let app = Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String ?? "?"
        // the same fixed tag leads the notes; what did not come up follows it so the catalog can split these
        let notes = "reached desktop; 1401 Mac \(app) (first login after install; driver did not come up: \(signs.joined(separator: ", ")))"
        let outcome = uploadReports(files: [summaryFile] + gathered.files, pendingFiles: [], in: dir, notes: notes, batch: newUploadBatch())
        print("reached-desktop report: \(outcome.ids.count) of \(1 + gathered.files.count) files sent (\(signs.joined(separator: ", ")))")
        return outcome.acknowledgements.contains { $0["name"] == "reached-desktop.txt" }
    }

    /// The outcome of one send attempt. On a success it takes the login item back out and leaves nothing behind; on a
    /// failure it counts the try and, once a few starts have failed, gives up and takes the item out too, so a machine
    /// that can never reach the site is not left running it login after login. Kept apart from the transport so the
    /// once-and-remove and the bounded-retry behaviour can be exercised without the network.
    @discardableResult
    static func advance(sent: Bool) -> Int32 {
        if sent {
            remove()
            print("reached-desktop report: sent")
            return 0
        }
        let tries = (state()["tries"] as? Int ?? 0) + 1
        if tries >= maxTries {
            remove()
            print("reached-desktop report: gave up after \(tries) tries")
            return 1
        }
        var s = state(); s["tries"] = tries
        // a counter that cannot be saved would never reach its limit: stop here instead of reporting at every login
        if !save(s) { remove(); print("reached-desktop report: gave up, the retry count could not be saved"); return 1 }
        print("reached-desktop report: not sent (try \(tries) of \(maxTries))")
        return 1
    }
}
