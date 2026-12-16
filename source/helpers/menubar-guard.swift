// menubar-guard: keeps a regular app (Finder) as the owner of the menu bar whenever nothing owns it.
//
// The system starts Finder and, separately, background UI servers. One of them, AccessibilityUIServer, is entitled to
// activate unconditionally and makes itself the front app as soon as it launches. On a Mac whose Finder checks in
// first, Finder already owns the menu bar and keeps it. When Finder checks in later, or loses its bring-to-front to
// an app the session restored, no app has ever owned the menu bar, so the system slides the bar off screen and leaves
// it there. The same state returns later whenever the owning app goes away while only background apps remain (Finder
// relaunched, the last regular app quit while a background server is front).
//
// This agent stays resident. It looks every 2 seconds, and only when ALL of these hold for two looks in a row
//   - the session is on the console and the screen is not locked,
//   - no app owns the menu bar,
//   - the front app is not a regular app (a regular front app is given the bar by the system),
//   - Finder is running and has finished launching,
// it activates Finder. It never opens Finder (no reopen event, no new window) and acts at most once in 15 seconds.
// Every action and its result is logged to ~/Library/Logs/NullMoth/menubar-guard.log (kept under 256 KB).
//
// MENUBAR_GUARD_FORCE=1 (testing): act once even though the bar has an owner, then exit, to prove the recovery.
// MENUBAR_GUARD_ONCE=1  (testing): decide once after Finder is up, log, exit 0 (the earlier one-shot behaviour).
import AppKit
import CoreGraphics
import Foundation

let env = ProcessInfo.processInfo.environment
let force = env["MENUBAR_GUARD_FORCE"] == "1"
let once = env["MENUBAR_GUARD_ONCE"] == "1"
let logURL = FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Library/Logs/NullMoth/menubar-guard.log")
let logMax: UInt64 = 256 * 1024   // chosen here: years of one-line entries; a runaway loop cannot fill the disk
try? FileManager.default.createDirectory(at: logURL.deletingLastPathComponent(), withIntermediateDirectories: true)

func log(_ s: String) {
    let line = "\(ISO8601DateFormatter().string(from: Date())) \(s)\n"
    if let size = (try? FileManager.default.attributesOfItem(atPath: logURL.path))?[.size] as? UInt64, size > logMax {
        let old = logURL.appendingPathExtension("1")
        try? FileManager.default.removeItem(at: old)
        try? FileManager.default.moveItem(at: logURL, to: old)
    }
    if let h = try? FileHandle(forWritingTo: logURL) { h.seekToEndOfFile(); h.write(line.data(using: .utf8)!); try? h.close() }
    else { try? line.write(to: logURL, atomically: true, encoding: .utf8) }
}

struct Look {
    let owner: NSRunningApplication?
    let front: NSRunningApplication?
    let finder: NSRunningApplication?
    let usable: Bool        // on the console and not locked
    let why: String         // when not usable
}
func look() -> Look {
    let ws = NSWorkspace.shared
    var usable = true, why = ""
    if let d = CGSessionCopyCurrentDictionary() as? [String: Any] {
        if (d["kCGSSessionOnConsoleKey"] as? Bool) == false { usable = false; why = "session not on the console" }
        if (d["CGSSessionScreenIsLocked"] as? Bool) == true { usable = false; why = "screen locked" }
    } else { usable = false; why = "no session dictionary" }   // a check that cannot run does not act
    return Look(owner: ws.menuBarOwningApplication, front: ws.frontmostApplication,
                finder: NSRunningApplication.runningApplications(withBundleIdentifier: "com.apple.finder").first,
                usable: usable, why: why)
}
func describe(_ a: NSRunningApplication?) -> String { a.map { "\($0.bundleIdentifier ?? "?")[\($0.processIdentifier)]" } ?? "none" }

let period: TimeInterval = 2          // chosen here: the bar is back within ~4 s; two property reads per look
let needed = 2                        // looks in a row before acting: app switches pass through an owner-less instant
let minGap: TimeInterval = 15         // at most one activation per 15 s: a refused activation cannot become a storm
var streak = 0
var lastAct = Date.distantPast
var pending = false                   // an activation was made and its result is not logged yet
var acts = 0
var firstDecisionLogged = false

log("started pid \(ProcessInfo.processInfo.processIdentifier)\(force ? " (force)" : "")\(once ? " (once)" : "")")
while true {
    RunLoop.current.run(until: Date().addingTimeInterval(firstDecisionLogged ? period : 0.5))
    let s = look()
    guard let finder = s.finder, finder.isFinishedLaunching else { streak = 0; continue }

    if pending {
        if s.owner == nil && Date().timeIntervalSince(lastAct) <= 5 { continue }
        log(s.owner != nil ? "menu bar owner now \(describe(s.owner)), front \(describe(s.front))"
                           : "still no menu bar owner 5 s after activating Finder (front \(describe(s.front)))")
        pending = false
        if force || once { exit(s.owner != nil ? 0 : 1) }
    }
    let ownerless = s.owner == nil && s.front?.activationPolicy != .regular
    var act = false
    if force && acts == 0 {
        firstDecisionLogged = true
        act = true
    } else {
        if !firstDecisionLogged {
            firstDecisionLogged = true
            if !ownerless {
                log("nothing to do: menu bar owner \(describe(s.owner)), front \(describe(s.front))")
                if once { exit(0) }
            }
        }
        if !ownerless { streak = 0; continue }
        if !s.usable { streak = 0; continue }                 // locked or not on the console: not ours to touch
        streak += 1
        act = streak >= needed
    }
    if !act || Date().timeIntervalSince(lastAct) < minGap { continue }
    log("menu bar has no owner and the front app is \(describe(s.front)); activating Finder")
    // Activate, never open: opening a running Finder sends it a reopen event and makes a window; activation does neither.
    if !finder.activate(options: [.activateAllWindows]) { log("Finder refused activation") }
    lastAct = Date(); pending = true; acts += 1; streak = 0
}
