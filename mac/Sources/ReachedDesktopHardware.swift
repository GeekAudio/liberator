import Foundation

// The hardware lines of the desktop report: audio, display adapters, input drivers, brightness and sleep.
extension ReachedDesktop {
    /// The audio hardware behind the "audio:" line: each HD-audio controller's PCI ID with the layout-id the boot setup
    /// gave it, and the codecs macOS attached to it. 2.5.3's reports showed one desktop in five with no output device
    /// and nothing that told a missing codec driver from a wrong layout-id or a codec AppleALC does not know.
    /// What NMXAudio, the macOS 26 HD Audio driver, did this boot. The codec line above reads AppleHDA's objects, which
    /// macOS 26 does not have, so on 26 it says "none attached" even when NMXAudio found every codec; 56 machines on 2.7
    /// reported NMXAudio loaded and no output device, and nothing in the report said why. These lines say: attached or
    /// not, parked by its boot guard or not, how many output engines it published, and its own kernel messages (codecs
    /// found, channels that did not initialise, "no driver took"). Facts from the driver only; no device names a user set.
    static func audioDriverLines() -> String {
        audioDriverLines(ioreg: sh("/usr/sbin/ioreg", ["-r", "-c", "NMXAudio", "-l", "-w0"]),
                         log: sh("/usr/bin/log", ["show", "--last", "boot", "--style", "compact", "--predicate",
                                                  "process == \"kernel\" AND (sender == \"NMXAudio\" OR eventMessage CONTAINS \"NMXAudio\")"]))
    }

    static func audioDriverLines(ioreg: String, log: String) -> String {
        // NMXAudio's own kernel lines are read whether or not it attached: "no driver took <id>" is the line that names the
        // controller the driver was offered and refused, and it is the only place that happens when nothing attached.
        func kernelLines() -> String {
            let msgs = log.components(separatedBy: "\n").filter { $0.contains("NMXAudio") && !$0.hasPrefix("Timestamp") }
                .map { l -> String in
                    let body = l.range(of: "NMXAudio").map { String(l[$0.lowerBound...]) } ?? l
                    return "  " + String(body.prefix(160)) }
            return msgs.suffix(20).map { $0 + "\n" }.joined()
        }
        if !ioreg.contains("class NMXAudio,") { return "audio driver (NMXAudio): not attached to any controller\n" + kernelLines() }
        let state = ioreg.components(separatedBy: "\n").first { $0.contains("\"nullmoth-audio-state\"") }
            .flatMap { $0.components(separatedBy: "= ").last }?.trimmingCharacters(in: CharacterSet(charactersIn: "\" ")) ?? "running"
        let engines = ioreg.components(separatedBy: "class NMXAudioEngine,").count - 1
        var out = "audio driver (NMXAudio): attached, \(state), \(engines) engine(s)\n"
        // the driver's own codec diagnosis string, when it publishes one
        if let diag = ioreg.components(separatedBy: "\n").first(where: { $0.contains("\"nmx-hda-diag\"") })?.components(separatedBy: "= ").last {
            out += "  nmx-hda-diag: " + String(diag.trimmingCharacters(in: CharacterSet(charactersIn: "\" ")).prefix(200)) + "\n"
        }
        out += kernelLines()
        return out
    }

    /// Every display-class PCI function (class 03xx) as vendor:device, and whether any driver attached under it. The
    /// field reports said "no Metal device" for hybrid laptops, AMD cards on macOS 27 and Meteor Lake graphics without
    /// saying which functions the machine has or which of them anything claimed; this line says both, ids only.
    static func displayAdaptersLine() -> String {
        displayAdaptersLine(pci: sh("/usr/sbin/ioreg", ["-r", "-c", "IOPCIDevice", "-d", "2", "-a"]))
    }

    static func displayAdaptersLine(pci: String) -> String {
        guard !pci.isEmpty, let d = pci.data(using: .utf8),
              let devs = (try? PropertyListSerialization.propertyList(from: d, format: nil)) as? [[String: Any]]
        else { return "display adapters: unknown" }
        func le(_ v: Any?) -> UInt32? {
            guard let d = v as? Data, !d.isEmpty else { return nil }
            return d.prefix(4).enumerated().reduce(UInt32(0)) { $0 | UInt32($1.element) << (8 * UInt32($1.offset)) }
        }
        let gpus = devs.filter { (le($0["class-code"]) ?? 0) >> 16 == 0x03 }.map { g -> String in
            // -a plist: IORegistryEntryChildren is an array of dicts, each with its IOObjectClass
            let kids = ((g["IORegistryEntryChildren"] as? [[String: Any]]) ?? []).compactMap { $0["IOObjectClass"] as? String }
            return String(format: "%04X:%04X", le(g["vendor-id"]) ?? 0, le(g["device-id"]) ?? 0)
                + (kids.isEmpty ? " (nothing attached)" : " (driver attached: " + kids.prefix(6).joined(separator: ", ") + ")")
        }
        return "display adapters: " + (gpus.isEmpty ? "none found" : gpus.joined(separator: ", "))
    }

    static func audioHardwareLine() -> String {
        audioHardwareLine(pci: sh("/usr/sbin/ioreg", ["-r", "-c", "IOPCIDevice", "-d", "1", "-a"]),
                          codecs: sh("/usr/sbin/ioreg", ["-r", "-c", "IOHDACodecDevice", "-d", "1", "-a"]),
                          nmx: sh("/usr/sbin/ioreg", ["-r", "-c", "NMXAudioDevice", "-d", "1", "-a"]))
    }

    /// Codecs are counted from Apple's HDA (IOHDACodecDevice) and from NullMoth's NMXAudio, which publishes one
    /// NMXAudioDevice per codec output ("NMXAudioDevice:NVIDIA (0x00ad) (HDMI/DP 8ch)") and no IOHDACodecDevice. Counting
    /// only Apple's made 10,546 3.x reports with working NVIDIA HDMI audio read "codecs none attached".
    static func audioHardwareLine(pci: String, codecs: String, nmx: String = "") -> String {
        func plist(_ s: String) -> [[String: Any]]? {
            guard !s.isEmpty, let d = s.data(using: .utf8) else { return nil }
            return (try? PropertyListSerialization.propertyList(from: d, format: nil)) as? [[String: Any]]
        }
        // PCI properties are little-endian data; layout-id may also arrive as a number from a device property
        func le(_ v: Any?) -> UInt32? {
            if let n = v as? Int { return UInt32(truncatingIfNeeded: n) }
            guard let d = v as? Data, !d.isEmpty else { return nil }
            return d.prefix(4).enumerated().reduce(UInt32(0)) { $0 | UInt32($1.element) << (8 * UInt32($1.offset)) }
        }
        guard let devs = plist(pci) else { return "audio hardware: unknown" }
        let hda = devs.filter { (le($0["class-code"]) ?? 0) >> 8 == 0x0403 }
        let ctl = hda.map { d -> String in
            let id = String(format: "%04X:%04X", le(d["vendor-id"]) ?? 0, le(d["device-id"]) ?? 0)
            return id + (le(d["layout-id"]).map { " (layout-id \($0))" } ?? " (no layout-id)")
        }
        // UNVERIFIED on hardware: the registry key that carries a codec's subsystem id. The first present of these is read;
        // when none is, only the vendor:device id is printed, as before.
        var cod = (plist(codecs) ?? []).compactMap { c -> String? in
            guard let v = le(c["IOHDACodecVendorID"]) else { return nil }
            var id = String(format: "%04X:%04X", v >> 16, v & 0xffff)
            if let sub = ["IOHDACodecSubsystemID", "IOHDACodecSubsystemId", "IOHDASubsystemID"].lazy.compactMap({ le(c[$0]) }).first {
                id += String(format: " sub %04X:%04X", sub >> 16, sub & 0xffff)
            }
            return id
        }
        // NMXAudio: "NMXAudioDevice:<codec> (<output>)" -> "NMXAudio <codec>", counted per output
        var nmxCount: [String: Int] = [:]
        for d in plist(nmx) ?? [] {
            guard let m = d["IOAudioDeviceModelID"] as? String, m.hasPrefix("NMXAudioDevice:") else { continue }
            var name = String(m.dropFirst("NMXAudioDevice:".count))
            if let r = name.range(of: " (", options: .backwards), name.hasSuffix(")") { name = String(name[..<r.lowerBound]) }
            nmxCount["NMXAudio " + name, default: 0] += 1
        }
        cod += nmxCount.map { $0.value > 1 ? "\($0.key) x\($0.value)" : $0.key }
        // Audio functions that are not HD Audio controllers (class 0x0401: the DSP / Smart Sound function of a PC whose BIOS
        // runs the audio in DSP mode). Listed with their class so "hidden HDA" is told from "no audio hardware".
        let dsp = devs.filter { (le($0["class-code"]) ?? 0) >> 8 == 0x0401 }.map { d in
            String(format: "%04X:%04X", le(d["vendor-id"]) ?? 0, le(d["device-id"]) ?? 0) + " (class 0401)"
        }
        return "audio hardware: " + (ctl.isEmpty ? "no HD-audio controller" : "HDA " + ctl.joined(separator: ", "))
            + (dsp.isEmpty ? "" : "; DSP-mode functions " + dsp.joined(separator: ", "))
            + "; codecs " + (cod.isEmpty ? "none attached" : Array(Set(cod)).sorted().joined(separator: ", "))
    }

    /// Every audio-class PCI function with its class and subclass, so a machine whose HD-audio controller is hidden (DSP
    /// mode, class 0401) reads differently from one with no audio hardware at all: `audio functions: 8086:51CA 0401, 10DE:228B 0403`.
    static func audioFunctionsLine() -> String {
        audioFunctionsLine(pci: shBounded("/usr/sbin/ioreg", ["-r", "-c", "IOPCIDevice", "-d", "1", "-a"]))
    }
    static func audioFunctionsLine(pci: String) -> String {
        guard let devs = ioregPlist(pci) else { return "audio functions: unknown" }
        let fns = devs.compactMap { d -> String? in
            let cls = (le32(d["class-code"]) ?? 0) >> 8
            guard cls == 0x0401 || cls == 0x0403 else { return nil }
            return String(format: "%04X:%04X %04X", le32(d["vendor-id"]) ?? 0, le32(d["device-id"]) ?? 0, cls)
        }
        return "audio functions: " + (fns.isEmpty ? "none" : fns.joined(separator: ", "))
    }

    /// How many of each input driver the registry holds, so a touchpad that did not work says whether VoodooInput and
    /// its transport driver were running.
    static func inputDriversLine() -> String {
        inputDriversLine(ioreg: ["VoodooInput", "VoodooI2CHIDDevice", "VoodooPS2TrackpadDevice"]
            .map { shBounded("/usr/sbin/ioreg", ["-r", "-c", $0, "-d", "1"]) }.joined(separator: "\n"))
    }
    static func inputDriversLine(ioreg: String) -> String {
        func n(_ cls: String) -> Int { ioreg.components(separatedBy: "<class \(cls),").count - 1 }
        return "input drivers: VoodooInput bound \(n("VoodooInput")), VoodooI2CHIDDevice \(n("VoodooI2CHIDDevice")), VoodooPS2TrackpadDevice \(n("VoodooPS2TrackpadDevice"))"
    }

    /// Whether the panel has a backlight control macOS can drive (a brightness slider that works), read from the registry's
    /// backlight display class and its display parameters. `unknown` when the registry itself answered nothing: ioreg
    /// prints nothing both for "no match" and for a failed or timed-out run, so a platform-expert query is the positive
    /// control. UNVERIFIED on hardware: the class name AppleBacklightDisplay and the "brightness" parameter key.
    static func brightnessLine() -> String {
        brightnessLine(backlight: shBounded("/usr/sbin/ioreg", ["-r", "-c", "AppleBacklightDisplay", "-d", "1"]),
                       params: shBounded("/usr/sbin/ioreg", ["-r", "-k", "IODisplayParameters", "-d", "1", "-w0"]),
                       control: shBounded("/usr/sbin/ioreg", ["-r", "-c", "IOPlatformExpertDevice", "-d", "1"]))
    }
    static func brightnessLine(backlight: String, params: String, control: String) -> String {
        if control.isEmpty { return "brightness: unknown" }
        let yes = backlight.contains("AppleBacklightDisplay") || params.lowercased().contains("\"brightness\"")
        return "brightness: backlight control " + (yes ? "yes" : "no")
    }

    /// Sleep settings and why the machine last woke and slept: hibernatemode, standby, whether a lid exists, and the
    /// reason words of the last wake and the sleep before it (no dates). `unknown` when a tool answered nothing.
    static func sleepLine() -> String {
        sleepLine(pmset: shBounded("/usr/bin/pmset", ["-g"]), clamshell: shBounded("/usr/sbin/ioreg", ["-r", "-k", "AppleClamshellState", "-d", "1"]),
                  log: shBounded("/usr/bin/pmset", ["-g", "log"]))
    }
    static func sleepLine(pmset: String, clamshell: String, log: String) -> String {
        func setting(_ key: String) -> String {
            for l in pmset.split(separator: "\n") {
                let w = l.split(whereSeparator: { $0 == " " || $0 == "\t" })
                if w.count >= 2, w[0] == key { return String(w[1]) }
            }
            return "unknown"
        }
        func reason(_ l: Substring) -> String {
            guard let r = l.range(of: "due to ") else { return "unknown" }
            var t = String(l[r.upperBound...])
            for stop in [":", " Using ", " Charge"] { if let c = t.range(of: stop) { t = String(t[..<c.lowerBound]) } }
            return t.trimmingCharacters(in: CharacterSet(charactersIn: "' \t"))
        }
        let lines = log.split(separator: "\n")
        let wakes = lines.filter { $0.contains(" Wake ") && $0.contains("due to ") }
        let sleeps = lines.filter { $0.contains(" Sleep ") && !$0.contains(" Wake ") && $0.contains("due to ") }
        let history = log.isEmpty ? "unknown" : (wakes.isEmpty && sleeps.isEmpty ? "no sleep yet this boot"
            : "last wake: \(wakes.last.map(reason) ?? "none"); previous sleep: \(sleeps.last.map(reason) ?? "none")")
        let lid = pmset.isEmpty ? "unknown" : (clamshell.contains("AppleClamshellState") ? "yes" : "no")
        return "sleep: hibernatemode \(pmset.isEmpty ? "unknown" : setting("hibernatemode")), standby \(pmset.isEmpty ? "unknown" : setting("standby")), lid \(lid), \(history)"
    }
}
