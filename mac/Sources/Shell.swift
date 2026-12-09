// 1401
// Copyright (c) 2026 NullMoth Systems. SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

import Foundation

func sh(_ path: String, _ args: [String]) -> String {
    let p = Process(); p.executableURL = URL(fileURLWithPath: path); p.arguments = args
    let o = Pipe(); p.standardOutput = o; p.standardError = Pipe()
    do { try p.run() } catch { return "" }
    let d = o.fileHandleForReading.readDataToEndOfFile(); p.waitUntilExit()
    return String(decoding: d, as: UTF8.self)
}
/// sh() with a time limit: "" when the command does not finish in `seconds` (it is stopped). For lookups that must
/// never hold up a send, such as a directory service or network query that can hang.
func shBounded(_ path: String, _ args: [String], seconds: Double) -> String {
    let p = Process(); p.executableURL = URL(fileURLWithPath: path); p.arguments = args
    let o = Pipe(); p.standardOutput = o; p.standardError = FileHandle.nullDevice
    do { try p.run() } catch { return "" }
    final class Box { var data = Data() }
    let box = Box(), done = DispatchSemaphore(value: 0)
    DispatchQueue.global().async { box.data = o.fileHandleForReading.readDataToEndOfFile(); done.signal() }
    if done.wait(timeout: .now() + seconds) == .timedOut { p.terminate(); return "" }
    p.waitUntilExit()
    return String(decoding: box.data, as: UTF8.self)
}
func sysctl(_ k: String) -> String { sh("/usr/sbin/sysctl", ["-n", k]).trimmingCharacters(in: .whitespacesAndNewlines) }
