import Foundation

// Privileged.run reports that the command has started, while it is still running (admin: false needs no password).
var failures = 0
func arm(_ name: String, _ ok: Bool, _ detail: String = "") {
    print((ok ? "  ok   " : "  FAIL ") + name + (detail.isEmpty ? "" : "   [\(detail)]"))
    if !ok { failures += 1 }
}

let lock = NSLock()
var startedAt: Date? = nil
let begun = Date()
let r = Privileged.run("/bin/sleep 3; echo finished", timeout: 30, admin: false, started: {
    lock.lock(); startedAt = Date(); lock.unlock()
})
let ended = Date()
lock.lock(); let s = startedAt; lock.unlock()
arm("the started call comes while the command is still running", s != nil && s! < ended.addingTimeInterval(-1.5),
    s.map { String(format: "started %.2fs, ended %.2fs", $0.timeIntervalSince(begun), ended.timeIntervalSince(begun)) } ?? "never called")
arm("the command's output still comes back", r.output.contains("finished") && r.error == nil, r.output)

var calls = 0
let q = Privileged.run("echo quick", timeout: 30, admin: false, started: { lock.lock(); calls += 1; lock.unlock() })
Thread.sleep(forTimeInterval: 1)
lock.lock(); let n = calls; lock.unlock()
arm("a command that finishes at once calls started at most once", n <= 1 && q.output.contains("quick"), "calls=\(n)")

let none = Privileged.run("echo plain", timeout: 30, admin: false)
arm("no callback is fine", none.output.contains("plain") && none.error == nil)

// Hostile strings through the quoting every privileged shell line uses: the shell must see the text back unchanged,
// and no command in it may run. (Run on a Mac: each case starts /bin/sh.)
func shellEcho(_ quoted: String) -> String? {
    let p = Process()
    p.executableURL = URL(fileURLWithPath: "/bin/sh")
    p.arguments = ["-c", "printf %s " + quoted]
    let out = Pipe()
    p.standardOutput = out
    p.standardError = FileHandle.nullDevice
    do { try p.run() } catch { return nil }
    let data = out.fileHandleForReading.readDataToEndOfFile()
    p.waitUntilExit()
    return String(data: data, encoding: .utf8)
}
let canary = "/tmp/1401-quote-canary-\(getpid())"
try? FileManager.default.removeItem(atPath: canary)
let hostile = ["plain", "it's", "'; touch \(canary); '", "$(touch \(canary))", "`touch \(canary)`", "a\nb", "back\\slash", "\"dq\"",
               "$HOME ${PATH} *", "-n", "", "ünï\u{2028}code", "x'y'z''"]
for h in hostile {
    let got = shellEcho(Privileged.shellQuote(h))
    arm("the shell reads \(h.debugDescription) back unchanged", got == h, got.map { $0.debugDescription } ?? "no output")
}
arm("no command inside a hostile string ran", !FileManager.default.fileExists(atPath: canary))
// negative control: the same strings WITHOUT the quoting do run the command (the test can see a break-out)
_ = shellEcho("x; touch \(canary)")  // the hostile text with NO quoting: printf %s x; touch canary
arm("control: an unquoted break-out is seen by this test", FileManager.default.fileExists(atPath: canary))
try? FileManager.default.removeItem(atPath: canary)
let script = Privileged.bundleScript("/Applications/1401.app/Contents/Resources/nullmoth-setup.sh", ["it's; rm -rf /", "$(id)"], table: ["nullmoth-setup.sh": String(repeating: "0", count: 64)])
arm("every argument of a bundle script is passed through the quoting", script.contains(Privileged.shellQuote("it's; rm -rf /")) && script.contains(Privileged.shellQuote("$(id)")))
if failures > 0 { exit(1) }
