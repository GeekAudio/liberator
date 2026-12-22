import CryptoKit
import Foundation

var failures = 0
func arm(_ name: String, _ ok: Bool) { print((ok ? "  ok   " : "  FAIL ") + name); if !ok { failures += 1 } }

// The row layout is the one `systemextensionsctl list` prints (a real listing: tab-separated, state last in brackets).
// The "waiting for user" and "uninstall" wordings are from Apple's documented states and were not captured here.
func listing(_ state: String) -> String {
    "1 extension(s)\n--- com.apple.system_extension.driver_extension\nenabled\tactive\tteamID\tbundleID (version)\tname\t[state]\n"
        + "*\t*\tABCDE12345\tio.miniyv.yt6801ethernet (1.0.13/13)\tYT6801\t[\(state)]\n"
}
arm("an enabled extension is active", NetDriver.extensionState(listing("activated enabled")) == .active)
arm("an extension waiting for the user is pending approval", NetDriver.extensionState(listing("activated waiting for user")) == .pendingApproval)
arm("an extension waiting to uninstall is removing", NetDriver.extensionState(listing("terminated waiting to uninstall on reboot")) == .removing)
arm("a disabled one is reported as it is, not as active", NetDriver.extensionState(listing("activated disabled")) == .other("activated disabled"))
arm("a listing without it is absent", NetDriver.extensionState("0 extension(s)\n") == .absent)
let other = "1 extension(s)\n---\nenabled\tactive\tteamID\tbundleID (version)\tname\t[state]\n*\t*\tW5364U7YZB\tio.tailscale.ipn.macsys.network-extension (1.102.3/101.102.3)\tTailscale\t[activated enabled]\n"
arm("another vendor's active extension is not ours", NetDriver.extensionState(other) == .absent)
arm("a longer bundle id with the same prefix is not ours", NetDriver.extensionState(listing("activated enabled").replacingOccurrences(of: "yt6801ethernet (", with: "yt6801ethernet2 (")) == .absent)
arm("every state has its own sentence", Set([NetDriver.ExtensionState.active, .pendingApproval, .removing, .other("x"), .absent].map(NetDriver.say)).count == 5)

let good = Data("the pinned bytes".utf8)
let goodSha = SHA256.hash(data: good).map { String(format: "%02x", $0) }.joined()
arm("the exact file passes", NetDriver.refusal(good, size: good.count, sha256: goodSha) == nil)
arm("one changed byte is refused by the hash", NetDriver.refusal(Data("the pinned bytez".utf8), size: good.count, sha256: goodSha)?.contains("SHA-256") == true)
arm("a different length is refused before hashing", NetDriver.refusal(good + Data([0]), size: good.count, sha256: goodSha)?.contains("bytes") == true)
arm("the pinned constants are what the build notice names", NetDriver.size == 96841 && NetDriver.sha256.count == 64 && NetDriver.url.hasPrefix("https://github.com/MiniYv/yt6801-for-macOS/releases/download/v1.0.13/"))

arm("offered on macOS 26 with the adapter", NetDriver.offered(pci: [(0x8086, 0x1234), (0x1F0A, 0x6801)], major: 26))
arm("not offered on another macOS", !NetDriver.offered(pci: [(0x1F0A, 0x6801)], major: 15) && !NetDriver.offered(pci: [(0x1F0A, 0x6801)], major: 27))
arm("not offered without the adapter", !NetDriver.offered(pci: [(0x8086, 0x10D3), (0x10EC, 0x8168)], major: 26))
if failures > 0 { exit(1) }
