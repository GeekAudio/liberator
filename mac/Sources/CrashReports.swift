import Foundation

let crashDirs = ["/Library/Logs/DiagnosticReports", NSHomeDirectory() + "/Library/Logs/DiagnosticReports"]

let driverImages = ["NVMTLDriver", "libnvmtl_translate", "libvulkan_nouveau", "NVIDIAShared"]
let supportCrashProcesses = ["firefox", "plugin-container", "Blender"]
func supportCrashRank(_ name: String) -> Int? {
    if name.hasPrefix("macos-WindowServer") { return 3 }
    if supportCrashProcesses.contains(where: { name.lowercased().hasPrefix("macos-" + $0.lowercased() + "-") }) { return 3 }
    return nil
}

func userApplicationCrashes() -> [URL] {
    let fm = FileManager.default
    let dir = URL(fileURLWithPath: crashDirs[1])
    let files = ((try? fm.contentsOfDirectory(at: dir, includingPropertiesForKeys: [.contentModificationDateKey])) ?? [])
        .filter { $0.pathExtension == "ips" }
        .sorted { ((try? $0.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate) ?? .distantPast) >
                  ((try? $1.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate) ?? .distantPast) }
    return supportCrashProcesses.compactMap { process in
        files.first { $0.lastPathComponent.lowercased().hasPrefix(process.lowercased() + "-") }
    }
}
func involvesDriver(_ u: URL) -> Bool {
    guard let t = try? String(contentsOf: u, encoding: .utf8) else { return false }
    let body = t.split(separator: "\n", maxSplits: 1).last.map(String.init) ?? t
    if let j = try? JSONSerialization.jsonObject(with: Data(body.utf8)) as? [String: Any] {
        if let ps = j["panicString"] as? String { return panicNamesDriver(ps) }
        guard let fi = j["faultingThread"] as? Int, let th = j["threads"] as? [[String: Any]], fi < th.count,
              let fr = th[fi]["frames"] as? [[String: Any]], let imgs = j["usedImages"] as? [[String: Any]] else { return false }
        return fr.prefix(30).contains { f in
            let ii = f["imageIndex"] as? Int ?? -1
            let n = ii >= 0 && ii < imgs.count ? (imgs[ii]["name"] as? String ?? "") : ""
            return driverImages.contains { n.contains($0) }
        }
    }
    return panicNamesDriver(t)
}
func panicNamesDriver(_ p: String) -> Bool {
    guard let r = p.range(of: "Kernel Extensions in backtrace") else { return false }
    let tail = p[r.upperBound...].prefix(4000)
    let block = tail.components(separatedBy: "\n\n").first ?? String(tail)
    return block.contains("com.nullmoth.")
}

func driverCrashes(sinceInstallOnly: Bool = true) -> [URL] {
    let fm = FileManager.default
    let installed = (try? fm.attributesOfItem(atPath: "/Library/NullMoth/state"))?[.modificationDate] as? Date
    var out: [URL] = []
    for d in crashDirs {
        for n in (try? fm.contentsOfDirectory(atPath: d)) ?? [] where !n.hasPrefix(".") && (n.hasSuffix(".panic") || n.hasSuffix(".ips")) {
            let u = URL(fileURLWithPath: d).appendingPathComponent(n)
            let m = (try? fm.attributesOfItem(atPath: u.path))?[.modificationDate] as? Date ?? .distantPast
            if sinceInstallOnly, let installed, m < installed { continue }
            if involvesDriver(u) { out.append(u) }
        }
    }
    return out.sorted { $0.lastPathComponent < $1.lastPathComponent }
}
