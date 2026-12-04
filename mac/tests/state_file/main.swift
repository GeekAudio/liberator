import Foundation

// StateFile.write is how every saved choice reaches the disk. It must say false when nothing was written, and leave
// nothing half-written behind.
var failures = 0
func arm(_ name: String, _ ok: Bool, _ detail: String = "") {
    print((ok ? "  ok   " : "  FAIL ") + name + (detail.isEmpty ? "" : "   [\(detail)]"))
    if !ok { failures += 1 }
}

let fm = FileManager.default
let root = fm.temporaryDirectory.appendingPathComponent("1401-statefile-\(getpid())")
try? fm.removeItem(at: root)
try! fm.createDirectory(at: root, withIntermediateDirectories: true)
func cleanup() {
    try? fm.setAttributes([.posixPermissions: 0o700], ofItemAtPath: root.appendingPathComponent("locked").path)
    try? fm.removeItem(at: root)
}

let good = root.appendingPathComponent("a/b/state.json")
arm("a writable place: true, and the missing folders are created", StateFile.write(["on": true], to: good) && fm.fileExists(atPath: good.path))
let back = (try? JSONSerialization.jsonObject(with: Data(contentsOf: good))) as? [String: Any]
arm("what was written reads back", back?["on"] as? Bool == true, "\(String(describing: back))")
arm("writing again replaces it", StateFile.write(["on": false], to: good)
    && ((try? JSONSerialization.jsonObject(with: Data(contentsOf: good))) as? [String: Any])?["on"] as? Bool == false)

// a folder nobody can write into (the same shape as a full or read-only Application Support)
let locked = root.appendingPathComponent("locked")
try! fm.createDirectory(at: locked, withIntermediateDirectories: true)
try! fm.setAttributes([.posixPermissions: 0o500], ofItemAtPath: locked.path)
let blocked = locked.appendingPathComponent("sub/state.json")
if getuid() == 0 {
    print("  skip the unwritable-folder arms: root can write anywhere")
} else {
    arm("an unwritable folder: false", !StateFile.write(["on": true], to: blocked))
    arm("...and nothing was left behind", !fm.fileExists(atPath: blocked.path) && !fm.fileExists(atPath: blocked.deletingLastPathComponent().path))
}
// a path whose parent is a file, not a folder
let file = root.appendingPathComponent("plain")
try! Data("x".utf8).write(to: file)
arm("a parent that is a file: false", !StateFile.write(["on": true], to: file.appendingPathComponent("state.json")))
// something that cannot be turned into JSON must not write a file either
let bad = root.appendingPathComponent("bad.json")
arm("a value JSON cannot hold: false and no file", !StateFile.write(["x": Date()], to: bad) && !fm.fileExists(atPath: bad.path))
cleanup()
exit(failures > 0 ? 1 : 0)
