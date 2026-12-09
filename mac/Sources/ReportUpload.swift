import Foundation
import CryptoKit
import IOKit
import Metal
import Cocoa

// Read once per run of the app: every file of a send is redacted with the same list, without a dscl and networksetup
// call per file.
let personalNames: [String: String] = personalIdentities(run: { shBounded($0, $1, seconds: 10) })
func redact(_ s: String) -> String {
    let user = NSUserName(), full = NSFullUserName()
    let homes = [NSHomeDirectory(), URL(fileURLWithPath: "/Users").appendingPathComponent(user).path]
    var exact: [String: String] = [:]
    for k in ["ComputerName", "LocalHostName", "HostName"] {
        let v = sh("/usr/sbin/scutil", ["--get", k]).trimmingCharacters(in: .whitespacesAndNewlines)
        if v.count > 2 { exact[v] = "this-mac" }
    }
    for e in services("IOPlatformExpertDevice") {
        for k in ["IOPlatformSerialNumber", "IOPlatformUUID", "serial-number"] { if let v = str(e, k), v.count > 3 { exact[v] = "[removed]" } }
        IOObjectRelease(e)
    }
    for (k, v) in personalNames where exact[k] == nil { exact[k] = v }
    if full.count > 2 { exact[full] = "user" }
    for part in nameParts(full) where exact[part] == nil { exact[part] = "user" }
    if user.count > 2 { exact[user] = "user" }
    return redactSupportText(s, homes: homes, identities: exact)
}

func hardwareFacts() -> String {
    let os = ProcessInfo.processInfo.operatingSystemVersion
    let build = sh("/usr/bin/sw_vers", ["-buildVersion"]).trimmingCharacters(in: .whitespacesAndNewlines)
    let gpus = pciDisplays().map { "\($0["vendor"]!):\($0["device"]!) \($0["model"] as? String ?? "")" }.joined(separator: "; ")
    let mem = (UInt64(sysctl("hw.memsize")) ?? 0) >> 30
    let kexts = sh("/usr/bin/kmutil", ["showloaded", "--list-only"]).split(separator: "\n")
        .filter { $0.contains("com.nullmoth.") }.map { String($0.split(separator: " ").last(where: { $0.hasPrefix("com.") }) ?? "") }
    return """
    1401 crash report (made on this Mac; send it only if you want to)
    driver package : \(Package.version)
    macOS          : \(os.majorVersion).\(os.minorVersion).\(os.patchVersion) (\(build))
    CPU            : \(sysctl("machdep.cpu.brand_string")) (\(sysctl("hw.physicalcpu")) cores / \(sysctl("hw.logicalcpu")) threads)
    memory         : \(mem) GB
    Mac model      : \(sysctl("hw.model"))
    graphics       : \(gpus)
    driver kexts   : \(kexts.isEmpty ? "none loaded now" : kexts.joined(separator: ", "))
    OpenCore       : \(sh("/usr/sbin/nvram", ["4D1FDA02-38C7-4A6A-9CC6-4BCCA8B30102:opencore-version"]).split(separator: "\t").last.map { $0.trimmingCharacters(in: .whitespacesAndNewlines) } ?? "unknown")

    """
}

func failurePart(_ u: URL) -> String {
    guard let t = try? String(contentsOf: u, encoding: .utf8) else { return "" }
    var body = t
    if let j = t.split(separator: "\n", maxSplits: 1).last.flatMap({ try? JSONSerialization.jsonObject(with: Data($0.utf8)) as? [String: Any] }) {
        if let ps = j["panicString"] as? String { body = ps }
        else {
            var parts: [String] = []
            if let ex = j["exception"] { parts.append("exception: \(ex)") }
            if let te = j["termination"] { parts.append("termination: \(te)") }
            // Which memory the bad address fell in (a surface, a staging buffer, freed heap) and which plugin build
            // was loaded: the header names the package installed now, which may not be the one that crashed.
            if let vm = j["vmRegionInfo"] as? String { parts.append("vm region: \(vm.prefix(600))") }
            if let imgs = j["usedImages"] as? [[String: Any]] {
                for im in imgs where ["NVMTLDriver", "libvulkan_nouveau.dylib", "libnvmtl_translate.dylib"].contains(im["name"] as? String ?? "") {
                    parts.append("loaded \(im["name"] as? String ?? "?") uuid \(im["uuid"] as? String ?? "?")")
                }
            }
            if let fi = j["faultingThread"] as? Int, let th = j["threads"] as? [[String: Any]], fi < th.count,
               let fr = th[fi]["frames"] as? [[String: Any]], let imgs = j["usedImages"] as? [[String: Any]] {
                if let ts = th[fi]["threadState"] as? [String: Any] {
                    let names = ["rip", "rdi", "rsi", "rdx", "rcx", "rax", "rbx", "r8", "r9", "cr2", "x0", "x1", "x2", "x3", "pc", "far"]
                    let regs = names.compactMap { n -> String? in
                        guard let v = (ts[n] as? [String: Any])?["value"] as? NSNumber else { return nil }
                        return "\(n)=0x" + String(v.uint64Value, radix: 16)
                    }
                    if !regs.isEmpty { parts.append("registers: " + regs.joined(separator: " ")) }
                }
                parts.append("crashed thread \(fi):")
                for (i, f) in fr.prefix(40).enumerated() {
                    let ii = f["imageIndex"] as? Int ?? -1
                    let img = ii >= 0 && ii < imgs.count ? (imgs[ii]["name"] as? String ?? "?") : "?"
                    parts.append("  \(i) \(img) \(f["symbol"] as? String ?? "") +\(f["imageOffset"] ?? "")")
                }
            }
            body = parts.joined(separator: "\n")
        }
    }
    return String(body.prefix(120_000))
}

func makeReport(_ crashes: [URL]) -> String {
    var r = ""
    for u in crashes.suffix(3) {
        // The date and "before this install" ride in the header: 1.12 reports carried mediaanalysisd crashes from a 1.9
        // plugin (the return address fits only 1.3-1.9's drawPrimitives) and read as a 1.12 regression.
        let fmc = FileManager.default
        let when = (try? fmc.attributesOfItem(atPath: u.path))?[.modificationDate] as? Date
        let installed = (try? fmc.attributesOfItem(atPath: "/Library/NullMoth/state"))?[.modificationDate] as? Date
        let stamp = when.map { ISO8601DateFormatter().string(from: $0) } ?? "date unknown"
        let old = (when != nil && installed != nil && when! < installed!) ? ", BEFORE this driver install" : ""
        r += "\n=== \(u.lastPathComponent.replacingOccurrences(of: #"-\d{4}-\d{2}-\d{2}-\d{6}"#, with: "", options: .regularExpression)) (\(stamp)\(old)) ===\n"
        r += failurePart(u) + "\n"
    }
    return hardwareFacts() + redact(r)
}


/// Sends the files of one session as one batch: each is redacted and queued (ReportQueue, so an unsent file is retried
/// by the next send), uploaded with its SHA-256, confirmed, and the receipt is written beside them. Send logs and the
/// first-login report (ReachedDesktop) both send through here, so a redaction or queue rule changes in one place.
func uploadReports(files: [URL], pendingFiles: [URL], in dir: URL, notes: String, batch: String) -> UploadOutcome {
    var out = UploadOutcome()
    let prepared: ReportQueue.Prepared
    do {
        prepared = try ReportQueue.prepare(files: files, pendingFiles: pendingFiles, in: dir) { data in
            var bytes = data; bytes.removeAll { $0 == 0 }
            return Data(redact(String(decoding: bytes, as: UTF8.self)).utf8)
        }
    } catch {
        out.queued = false; out.errors.append(error.localizedDescription)
        return out
    }
    out.errors += prepared.warnings
    // the collector's own cap: Send logs now carries the whole-machine probe and findings.txt, and 16 left most of it
    // on the Mac (the server allows 120 uploads an hour from one address)
    let selected = ReportQueue.select(prepared.entries, limit: 48)
    if prepared.entries.count > selected.count { out.errors.append("More reports are saved for the next Send logs attempt.") }
    for entry in selected {
        let body = entry.bytes, sha = entry.sha, name = entry.name
        var req = URLRequest(url: URL(string: "https://nullmothsystems.com/api/upload")!, timeoutInterval: 60)
        req.httpMethod = "POST"; req.httpBody = body
        req.setValue("application/octet-stream", forHTTPHeaderField: "Content-Type")
        req.setValue(name.addingPercentEncoding(withAllowedCharacters: .alphanumerics) ?? "log.txt", forHTTPHeaderField: "X-File-Name")
        if let meta = uploadMetaHeader(notes: notes, batch: batch, reporter: ReportFreshness.token()) { req.setValue(meta, forHTTPHeaderField: "X-Meta") }
        req.setValue(sha, forHTTPHeaderField: "X-Content-SHA256")
        let outcome = uploadWithRetry(req, sha: sha)
        if let id = outcome.0 {
            out.ids.append(id); out.acknowledgements.append(["name": name, "sha256": sha, "id": id])
            do { try ReportQueue.confirm(entry, id: id, in: dir) }
            catch { out.errors.append("\(name): confirmed, but its local retry marker could not be updated.") }
        }
        if let error = outcome.1 { out.errors.append("\(name): \(error)") }
    }
    do {
        let receipt = try JSONSerialization.data(withJSONObject: ["batch": batch, "confirmed": out.acknowledgements, "errors": out.errors], options: [.prettyPrinted, .sortedKeys])
        _ = try SavedReports.create(receipt, in: dir, name: "upload-receipt.json")
    } catch { out.errors.append("The upload receipt could not be saved; collected files remain locally.") }
    return out
}

/// The driver part of Send logs' collection (driver state, this boot's kernel and plugin lines, WindowServer crashes),
/// run as the logged-in user with no password prompt: the same collector scripts in their "driver" scope
/// (nullmoth-log-capture.sh, nullmoth-setup.sh --collect-logs), the same import. Returns the collector's warnings;
/// the files land in dir.
func collectDriverLogs(into dir: URL) -> [String] {
    guard let script = Bundle.main.resourceURL?.appendingPathComponent("nullmoth-log-capture.sh").path else { return ["the collector script is missing from the app"] }
    let run = Privileged.run(Privileged.bundleScript(script, [], env: "NULLMOTH_COLLECT_SCOPE=driver "), timeout: 7 * 60, admin: false)
    var warnings: [String] = []
    do { warnings += try SavedReports.importCollection(run.output, to: dir) }
    catch { warnings.append("Driver log collection was incomplete: \(error.localizedDescription)") }
    if let error = run.error { warnings.append(redact(error)) }
    return warnings
}

func writeReport(_ crashes: [URL], to dst: URL) -> Bool {
    (try? makeReport(crashes).write(to: dst, atomically: true, encoding: .utf8)) != nil
}
