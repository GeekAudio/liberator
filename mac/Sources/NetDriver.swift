// 1401
// Copyright (c) 2026 NullMoth Systems. SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

import CryptoKit
import Foundation

/// The author's own DriverKit driver for the Motorcomm YT6801 Gigabit Ethernet adapter (PCI 1F0A:6801).
/// It is a system extension inside the author's installer app, so Liberator only fetches that app from the author's GitHub
/// release (pinned by size and SHA-256), opens it, and then reports what macOS says about the extension. Nothing is installed
/// silently, and nothing is hosted or mirrored by NullMoth. The same pin is in p1401/community_net.py.
enum NetDriver {
    static let author = "MiniYv"
    static let licence = "GPL-2.0"
    static let tag = "v1.0.13"
    static let page = "https://github.com/MiniYv/yt6801-for-macOS/releases"
    static let url = "https://github.com/MiniYv/yt6801-for-macOS/releases/download/v1.0.13/YT6801-Installer-1.0.13.zip"
    static let size = 96841
    static let sha256 = "55ffb4b6886c64f0b0e01700ef7b9e02a48cd789f8b99741ab0c47dbe4344a1f"
    static let bundleId = "io.miniyv.yt6801ethernet"
    static let vendor: UInt32 = 0x1F0A
    static let device: UInt32 = 0x6801
    /// The author shows it running on macOS 26 only, so it is offered there only.
    static let macOSMajor = 26

    /// True when the adapter is on this Mac and the macOS is the one the author built for.
    static func offered(pci: [(vendor: UInt32, device: UInt32)], major: Int) -> Bool {
        major == macOSMajor && pci.contains { $0.vendor == vendor && $0.device == device }
    }

    /// nil when the bytes are exactly the pinned file, otherwise the reason they are refused.
    static func refusal(_ data: Data, size: Int = NetDriver.size, sha256 expected: String = NetDriver.sha256) -> String? {
        if data.count != size { return "the file is \(data.count) bytes, the author's release is \(size)" }
        let got = SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined()
        return got == expected ? nil : "its SHA-256 does not match the author's release"
    }

    enum ExtensionState: Equatable { case absent, active, pendingApproval, removing, other(String) }

    /// What `systemextensionsctl list` says about the driver's extension: one tab-separated row per extension,
    /// "enabled active teamID bundleID (version) name [state]".
    static func extensionState(_ listing: String, bundleId: String = NetDriver.bundleId) -> ExtensionState {
        for line in listing.split(separator: "\n") {
            let f = line.split(separator: "\t", omittingEmptySubsequences: false).map(String.init)
            guard f.count >= 6, f[3].hasPrefix(bundleId + " ") || f[3] == bundleId else { continue }
            let s = f[5].trimmingCharacters(in: CharacterSet(charactersIn: "[] "))
            if s.contains("waiting for user") { return .pendingApproval }
            if s.contains("uninstall") || s.hasPrefix("terminated") { return .removing }
            if s == "activated enabled" { return .active }
            return .other(s)
        }
        return .absent
    }

    /// The one line the window shows for each state.
    static func say(_ s: ExtensionState) -> String {
        switch s {
        case .active: return "The YT6801 driver is active. Plug in a cable; it appears under Network."
        case .pendingApproval: return "macOS is waiting for you: open System Settings, Privacy & Security, scroll down and press Allow for the YT6801 extension (on macOS 26 it may be under General, Login Items & Extensions, Driver Extensions). Then check again."
        case .removing: return "macOS is removing the YT6801 extension. Restart the Mac, then run the author's installer again."
        case .other(let why): return "macOS lists the YT6801 extension as \"\(why)\", which is not active. Open the author's installer again, or see \(page)."
        case .absent: return "macOS does not list the YT6801 extension yet. Open the author's installer, press its install button, then check again."
        }
    }
}
