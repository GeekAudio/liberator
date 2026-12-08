#!/usr/bin/env python3
"""The one-time "reached the desktop" confirmation (Sources/ReachedDesktop.swift): opt-in during setup, sent once at the
first login after an install, and self-removing. The arms below read the Swift for the rules, then compile the real
ReachedDesktop with the install's surrounding calls stubbed and a throwaway HOME, and prove the behaviour: (a) without
consent nothing is armed and nothing is sent, (b) with consent the login item is written, runs the report binary, and is
taken back out once a send succeeds, and (c) a send that keeps failing is retried a bounded number of times and then
removed too. No network is used: the send is driven directly through its outcome."""
import pathlib
import subprocess
import sys
import tempfile
import sys as _sys, pathlib as _pl; _sys.path.insert(0, str(_pl.Path(__file__).resolve().parents[2] / "mac" / "tools")); from mac_source import read_swift  # noqa: E402,E401

ROOT = pathlib.Path(__file__).resolve().parents[1]
src = (ROOT / "Sources/ReachedDesktop.swift").read_text()
src_saved = (ROOT / "Sources/SavedReports.swift").read_text()
main_saved = (ROOT / "Sources/ReportUpload.swift").read_text()
tester = (ROOT / "Sources/TesterLane.swift").read_text()
main = read_swift(ROOT / "Sources/main.swift")
fails = 0


def arm(name, ok, detail=""):
    global fails
    print(("ok   " if ok else "FAIL ") + name + (f" ({detail})" if detail else ""))
    fails += not ok


# --- the rules, read from the source ---
armf = src.split("static func arm(", 1)[1].split("static func remove(", 1)[0]
arm("without consent it arms nothing and clears any prior arming",
    "if !consent { remove(); return nil }" in armf)
arm("arming is refused when another user could replace 1401", "p & 0o002 != 0" in armf)
arm("the login item runs the reached-desktop report once at login",
    '"--reached-desktop"' in armf and '"RunAtLoad": true' in armf)
arm("the installed app dispatches the reached-desktop report",
    'argv.contains("--reached-desktop")' in main and "ReachedDesktop.report()" in main)

reportf = src.split("static func report()", 1)[1].split("static func advance(", 1)[0]
summf = src.split("static func summary()", 1)[1].split("static func featureLines()", 1)[0]
arm("every summary carries the NVRM state line, on every macOS (not only 27)",
    "s += nvrmStateLine() + \"\\n\"" in summf
    and summf.index("s += nvrmStateLine()") < summf.index("if ProcessInfo.processInfo.operatingSystemVersion.majorVersion >= 27"))
arm("the report does nothing without consent or once already sent",
    '(s["consent"] as? Bool) == true' in reportf and '(s["sent"] as? Bool) != true' in reportf)
arm("the summary waits until the driver's 60 s headless check is due (uptime 150 s), so a muxless laptop is not "
    "reported as no Metal device", "let settle = 150 - ProcessInfo.processInfo.systemUptime" in reportf
    and reportf.index("Thread.sleep(forTimeInterval: settle)") < reportf.index("let text = summary()"))
arm("what is sent is redacted first, like Send logs", "let text = summary()" in reportf and "redact(text)" in reportf)
arm("a first login where the driver did not come up sends the driver files, a clean one the short text alone",
    "let signs = failureSigns(text)" in reportf and "if !signs.isEmpty { return advance(sent: reportFailure(text, signs: signs)) }" in reportf
    and '"reached-desktop.txt", forHTTPHeaderField: "X-File-Name"' in reportf)
failf = src.split("static func reportFailure(", 1)[1].split("static func advance(", 1)[0]
arm("the failed report goes through Send logs' own upload path, one batch", "uploadReports(files: [summaryFile] + gathered.files" in failf
    and "newUploadBatch()" in failf)
arm("its notes lead with the reached-desktop tag", '"reached desktop; 1401 Mac' in failf)
arm("the driver files are collected by the same collector scripts, in their driver scope, with no password",
    'NULLMOTH_COLLECT_SCOPE=driver' in main and 'admin: false' in main.split("func collectDriverLogs(into dir: URL)", 1)[1].split("\n}\n", 1)[0]
    and "nullmoth-log-capture.sh" in main.split("func collectDriverLogs(into dir: URL)", 1)[1].split("\n}\n", 1)[0])
setup = (ROOT / "Resources/nullmoth-setup.sh").read_text()
capture = (ROOT / "Resources/nullmoth-log-capture.sh").read_text()
arm("the collector's driver scope runs without root and keeps the driver sections only",
    'SCOPE=${NULLMOTH_COLLECT_SCOPE:-full}' in setup and '[ "$SCOPE" = driver ]; } ||' in setup
    and setup.count("want full") >= 8 and 'elif [ "${NULLMOTH_COLLECT_SCOPE:-}" = driver ]; then' in capture)
arm("it posts to the same upload endpoint", "nullmothsystems.com/api/upload" in reportf)
arm("the notes lead with the fixed reached-desktop tag so the catalog can find it",
    '"reached desktop;' in reportf)

advf = src.split("static func advance(", 1)[1]
arm("a successful send removes the login item", "if sent {\n            remove()" in advf)
arm("a bounded number of failed tries, then it removes itself too",
    "tries >= maxTries" in advf and "remove()" in advf.split("tries >= maxTries", 1)[1])

summ = src.split("static func summary()", 1)[1].split("static func report()", 1)[0]
for label, needle in [("macOS version and build", "sw_vers"), ("Mac model", 'sysctl("hw.model")'),
                      ("CPU brand", 'sysctl("machdep.cpu.brand_string")'), ("display PCI devices", "pciDisplays()"),
                      ("a Metal device", "MTLCreateSystemDefaultDevice()"), ("the NVIDIA driver", "com.nullmoth"),
                      ("1401's version", "CFBundleShortVersionString"), ("OpenCore's version", "opencore-version"),
                      ("each display's mode", "displayModes()"), ("the installed driver binaries' hashes", "installedComponents()")]:
    arm(f"the summary reports {label}", needle in summ)
# the release gate counts a "reached desktop" as a boot receipt for the exact binaries that ran: every component by path
comps = src.split("static let components:", 1)[1].split("= [", 1)[1].split("]", 1)[0]
for name, path in [("NVRM", "/Library/Extensions/NVRM.kext/Contents/MacOS/NVRM"),
                   ("NVAccel", "/Library/Extensions/NVAccel.kext/Contents/MacOS/NVAccel"),
                   ("NVRMFB", "/Library/Extensions/NVRMFB.kext/Contents/MacOS/NVRMFB"),
                   ("NVRMAGDC", "/Library/Extensions/NVRMAGDC.kext/Contents/MacOS/NVRMAGDC"),
                   ("NVMTLDriver", "/Library/GPUBundles/NVMTLDriver.bundle/Contents/MacOS/NVMTLDriver")]:
    arm(f"the installed {name} is hashed from its real path", f'("{name}", "{path}")' in comps)
arm("the recorded driver version rides along", "/Library/NullMoth/driver-version" in summ)
arm("display modes come from CoreGraphics (size and refresh rate per active display)",
    "CGGetActiveDisplayList" in summ and "CGDisplayCopyDisplayMode" in summ and "refreshRate" in summ)

# the install flow asks once, defaults to not sending, and arms only a successful install the user agreed to
runf = main.split("func run(mode:", 1)[1]
arm("the install flow asks for consent and defaults to not sending",
    "reachedDesktopConsent" in runf and 'addButton(withTitle: L10n.text("Send once after it boots"))' in runf
    and "a.runModal() == .alertFirstButtonReturn" in runf)
arm("it is armed only when a real install succeeded and the user agreed",
    "ReachedDesktop.arm(consent: succeeded && reachedDesktopConsent)" in runf)

# --- the behaviour, compiled and run against a throwaway HOME (no network) ---
RETRY_SLICE = src_saved.split('// retry-begin', 1)[1].split('// retry-end', 1)[0].split('\n', 1)[1]
harness = r'''
import Foundation
// The install's surroundings, stubbed so the state machine can be exercised on its own. `support` and the login item
// resolve under $HOME, which the test points at a throwaway directory; launchctl is a no-op here.
let support = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0].appendingPathComponent("NullMoth")
func sh(_ path: String, _ args: [String]) -> String { return "" }
func sysctl(_ k: String) -> String { return "" }
func redact(_ s: String) -> String { return s }
// ReachedDesktop sends through the app's timed session (CLL-L8, e4a4064); the harness stands in with the shared one
func timedSession(_ timeout: TimeInterval, resource: TimeInterval? = nil) -> URLSession { return URLSession.shared }
func pciDisplays() -> [[String: Any]] { return [] }
// The file hasher: a fixed digest for every component but one, which stands for a kext that is not installed.
func sha256(_ url: URL) -> String? { url.path.contains("NVRMAGDC") ? nil : String(repeating: "ab", count: 32) }
func newUploadBatch() -> String { return "batch" }
func uploadMetaHeader(notes: String, batch: String) -> String? { return nil }
let logs = FileManager.default.urls(for: .libraryDirectory, in: .userDomainMask)[0].appendingPathComponent("Logs/NullMoth")
// The shared upload path and the driver collector, counted instead of run: every call and every file name is recorded.
struct UploadOutcome { var queued = true; var ids: [String] = []; var errors: [String] = []; var acknowledgements: [[String: String]] = [] }
var uploads: [[String]] = []
func uploadReports(files: [URL], pendingFiles: [URL], in dir: URL, notes: String, batch: String) -> UploadOutcome {
    uploads.append(files.map { $0.lastPathComponent } + [notes])
    var o = UploadOutcome(); o.ids = files.map { _ in "NM-TEST" }
    o.acknowledgements = files.map { ["name": $0.lastPathComponent, "sha256": "x", "id": "NM-TEST"] }
    return o
}
var collectCalls = 0
func collectDriverLogs(into dir: URL) -> [String] {
    collectCalls += 1
    for n in ["driver-state.txt", "driver-kernel-log.txt", "driver-plugin-log.txt", "driver-crash-window.txt",
              "macos-WindowServer-2026-10-17-010203.ips", "gpu-all.txt", "collect.txt"] {
        try? "x".write(to: dir.appendingPathComponent(n), atomically: true, encoding: .utf8)
    }
    return []
}
enum SavedReports {
    static func session(in root: URL) throws -> URL {
        let d = root.appendingPathComponent("s-" + UUID().uuidString)
        try FileManager.default.createDirectory(at: d, withIntermediateDirectories: true); return d
    }
    static func create(_ data: Data, in dir: URL, name: String) throws -> URL {
        let u = dir.appendingPathComponent(name); try data.write(to: u); return u
    }
}
func uploadWithRetry(_ req: URLRequest, sha: String) -> (String?, String?) { return (nil, "stub") }
// the real retry logic, sliced out of SavedReports.swift
//RETRY_SLICE//

func exists(_ u: URL) -> Bool { FileManager.default.fileExists(atPath: u.path) }

// (a) no consent: nothing armed, nothing on disk
ReachedDesktop.arm(consent: false)
print("a_agent=\(exists(ReachedDesktop.agentFile))")
print("a_state=\(exists(ReachedDesktop.stateFile))")

// (b) consent: the login item is written and runs the report; one success takes it back out
let e = ReachedDesktop.arm(consent: true)
let plist = (try? String(contentsOf: ReachedDesktop.agentFile, encoding: .utf8)) ?? ""
print("b_armerr=\(e ?? "")")
print("b_agent=\(exists(ReachedDesktop.agentFile))")
print("b_flag=\(plist.contains("--reached-desktop"))")
print("b_consent=\((ReachedDesktop.state()["consent"] as? Bool) ?? false)")
print("b_tries=\((ReachedDesktop.state()["tries"] as? Int) ?? -1)")
let rc = ReachedDesktop.advance(sent: true)
print("b_rc=\(rc)")
print("b_agent_after=\(exists(ReachedDesktop.agentFile))")
print("b_state_after=\(exists(ReachedDesktop.stateFile))")

// (c) consent, but every send fails: retried a bounded number of times, then removed
_ = ReachedDesktop.arm(consent: true)
var traj: [String] = []
for i in 1...ReachedDesktop.maxTries {
    let r = ReachedDesktop.advance(sent: false)
    traj.append("\(i),\(r),\(exists(ReachedDesktop.agentFile)),\((ReachedDesktop.state()["tries"] as? Int) ?? -1)")
}
print("c_max=\(ReachedDesktop.maxTries)")
print("c_traj=" + traj.joined(separator: "|"))

// (d) the report text itself, as it would be sent (one line, base64, so the test can parse it whole)
print("d_summary=" + Data(ReachedDesktop.summary().utf8).base64EncodedString())

// (e) a first login where the driver did not come up attaches the driver files; a clean one collects nothing
let clean = "1401 reached the desktop\n\nMetal device: yes (NVIDIA GeForce RTX 3060)\nNVIDIA driver loaded (com.nullmoth): yes\n"
    + "installed NVRM: " + String(repeating: "ab", count: 32) + "\ninstalled NVMTLDriver: " + String(repeating: "cd", count: 32) + "\n"
let failed = "1401 reached the desktop\n\nMetal device: no\nNVIDIA driver loaded (com.nullmoth): no\n"
    + "installed NVRM: (not present)\ninstalled NVAccel: " + String(repeating: "ab", count: 32) + "\n"
print("e_clean_signs=\(ReachedDesktop.failureSigns(clean).count)")
print("e_failed_signs=" + ReachedDesktop.failureSigns(failed).joined(separator: ","))
let stale = clean + "loaded NVRM: 2.3.2, installed 2.4.4 STALE (the kernel runs a different build than the one on disk)\n"
    + "loaded NVRMFB: 2.4.4, installed 2.4.4\n"
print("e_stale_signs=" + ReachedDesktop.failureSigns(stale).joined(separator: ","))
let parked = failed + "boot state: nv-starts 0, nv-ok 1, boot-args keepsyms=1 nvfb=1 -nvoff amfi=0x80\n"
print("e_parked_signs=" + ReachedDesktop.failureSigns(parked).joined(separator: ","))
let notParked = failed + "boot state: nv-starts 0, nv-ok 1, boot-args keepsyms=1 -nvoffx nvfb=1\n"
print("e_notparked_signs=" + ReachedDesktop.failureSigns(notParked).joined(separator: ","))
let d1 = try! SavedReports.session(in: support)
let a1 = ReachedDesktop.attachments(for: clean, into: d1)
print("e_clean_calls=\(collectCalls)")
print("e_clean_files=\(a1.files.count)")
let d2 = try! SavedReports.session(in: support)
let a2 = ReachedDesktop.attachments(for: failed, into: d2)
print("e_failed_calls=\(collectCalls)")
print("e_failed_files=" + a2.files.map { $0.lastPathComponent }.joined(separator: ","))
let ok = ReachedDesktop.reportFailure(failed, signs: ReachedDesktop.failureSigns(failed))
print("e_report_ok=\(ok)")

// (f) the per-part lines, from a hackintosh's own shapes: HDMI + ALC897 audio, a virtual device the user named,
// Wi-Fi present but off, Bluetooth on, Ethernet carrying the default route. The fixture holds a paired headset's
// name, a network name and an address, none of which may reach the report.
let fProfiler = """
{"SPAudioDataType":[{"_items":[
  {"_name":"NVIDIA (0x00ad) (HDMI/DP 8ch)","coreaudio_device_output":2,"coreaudio_device_transport":"coreaudio_device_type_unknown","coreaudio_default_audio_output_device":"spaudio_yes"},
  {"_name":"Realtek ALC897 (Rear Analog)","coreaudio_device_output":2,"coreaudio_device_transport":"coreaudio_device_type_unknown"},
  {"_name":"PRIVATE-AGGREGATE-NAME","coreaudio_device_output":2,"coreaudio_device_transport":"coreaudio_device_type_virtual"}]}],
 "SPAirPortDataType":[{"spairport_airport_interfaces":[{"_name":"en1","spairport_status_information":"spairport_status_off",
   "spairport_wireless_card_type":"spairport_wireless_card_type_wifi (0x8086, 0x0AAA)",
   "spairport_current_network_information":{"_name":"PRIVATE-SSID"}}]}],
 "SPBluetoothDataType":[{"controller_properties":{"controller_state":"attrib_on","controller_chipset":"THIRD_PARTY_DONGLE","controller_transport":"USB"},
   "device_not_connected":[{"PRIVATE-HEADSET":{"device_address":"AA:BB:CC:DD:EE:FF"}}]}],
 "SPNetworkDataType":[{"_name":"Ethernet","hardware":"Ethernet","interface":"en0","type":"Ethernet","ip_address":["192.0.2.9"]},
   {"_name":"Wi-Fi","hardware":"AirPort","interface":"en1","type":"AirPort"}],
 "SPPowerDataType":[{"_name":"sppower_information"}]}
"""
let fHid = """
<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><array>
<dict><key>PrimaryUsagePage</key><integer>1</integer><key>PrimaryUsage</key><integer>6</integer><key>Transport</key><string>USB</string></dict>
<dict><key>PrimaryUsagePage</key><integer>13</integer><key>PrimaryUsage</key><integer>5</integer><key>Transport</key><string>I2C</string></dict>
</array></plist>
"""
let fLoaded = "  1  0 0x0 0x0 0x0 com.apple.kpi.bsd (25.7.0) UUID <>\n 70  0 0x0 0x0 0x0 as.vit9696.Lilu (1.7.3) UUID <8>\n 80  0 0x0 0x0 0x0 com.nullmoth.NVRM (2.5.2) UUID <8>"
let fLines = ReachedDesktop.featureLines(profiler: fProfiler, hid: fHid, showloaded: fLoaded, defaultRoute: "   route to: default\n  interface: en0\n")
print("f_lines=\(Data(fLines.joined(separator: "\n").utf8).base64EncodedString())")
let fEmpty = ReachedDesktop.featureLines(profiler: "", hid: "", showloaded: "", defaultRoute: "")
print("f_empty=\(Data(fEmpty.joined(separator: "\n").utf8).base64EncodedString())")
let fNoAudio = ReachedDesktop.featureLines(profiler: "{\"SPAudioDataType\":[{\"_items\":[]}]}", hid: "", showloaded: "", defaultRoute: "")
print("f_noaudio=\(fNoAudio.first ?? "")")
let xeLoaded = " 70  0 0x0 0x0 0x0 as.vit9696.Lilu (1.7.3) UUID <8>\n 90  0 0x0 0x0 0x0 org.b00t0x.WhateverXe (0.8.7) UUID <8>"
let xeWith = ReachedDesktop.featureLines(profiler: "", hid: "", showloaded: xeLoaded, defaultRoute: "", pkgs: { "com.apple.pkg.X\norg.b00t0x.WhateverXe.Graphics\n" })
print("f_xe_with=\(xeWith.last ?? "")")
let xeWithout = ReachedDesktop.featureLines(profiler: "", hid: "", showloaded: xeLoaded, defaultRoute: "", pkgs: { "com.apple.pkg.X\n" })
print("f_xe_without=\(xeWithout.last ?? "")")
let xeNone = ReachedDesktop.featureLines(profiler: "", hid: "", showloaded: "", defaultRoute: "", pkgs: { "org.b00t0x.WhateverXe.Graphics\n" })
print("f_xe_none=\(xeNone.contains { $0.hasPrefix("WhateverXe") } ? "yes" : "no")")
let hPci = """
<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><array>
<dict><key>class-code</key><data>AAMEAA==</data><key>vendor-id</key><data>hoAAAA==</data><key>device-id</key><data>0HoAAA==</data><key>layout-id</key><data>CwAAAA==</data></dict>
<dict><key>class-code</key><data>AAMEAA==</data><key>vendor-id</key><data>3hAAAA==</data><key>device-id</key><data>rSIAAA==</data></dict>
<dict><key>class-code</key><data>AAADAA==</data><key>vendor-id</key><data>3hAAAA==</data><key>device-id</key><data>WC0AAA==</data></dict>
</array></plist>
"""
let hCodec = """
<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><array>
<dict><key>IOHDACodecVendorID</key><integer>283904151</integer></dict>
</array></plist>
"""
// W8: the radios from the registry. A PCI Wi-Fi card (class 0280) with its subsystem, a PCIe Bluetooth function (0d11),
// a USB Bluetooth dongle (E0/1/1) and a USB device that is not Bluetooth; and a machine with a GPU only.
let rPci = """
<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><array>
<dict><key>class-code</key><data>AIACAA==</data><key>vendor-id</key><data>hoAAAA==</data><key>device-id</key><data>qgoAAA==</data><key>subsystem-vendor-id</key><data>hoAAAA==</data><key>subsystem-id</key><data>lAAAAA==</data></dict>
<dict><key>class-code</key><data>ABENAA==</data><key>vendor-id</key><data>hoAAAA==</data><key>device-id</key><data>ylEAAA==</data></dict>
<dict><key>class-code</key><data>AAADAA==</data><key>vendor-id</key><data>3hAAAA==</data><key>device-id</key><data>iyIAAA==</data></dict>
</array></plist>
"""
let rUsb = """
<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><array>
<dict><key>bDeviceClass</key><integer>224</integer><key>bDeviceSubClass</key><integer>1</integer><key>bDeviceProtocol</key><integer>1</integer><key>idVendor</key><integer>1161</integer><key>idProduct</key><integer>57617</integer><key>USB Serial Number</key><string>PRIVATE-SERIAL</string></dict>
<dict><key>bDeviceClass</key><integer>0</integer><key>bDeviceSubClass</key><integer>0</integer><key>bDeviceProtocol</key><integer>0</integer><key>idVendor</key><integer>4660</integer><key>idProduct</key><integer>22136</integer></dict>
</array></plist>
"""
let rGpuOnly = """
<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><array>
<dict><key>class-code</key><data>AAADAA==</data><key>vendor-id</key><data>3hAAAA==</data><key>device-id</key><data>iyIAAA==</data></dict>
</array></plist>
"""
let rLines = ReachedDesktop.featureLines(profiler: fProfiler, hid: fHid, showloaded: fLoaded, defaultRoute: "", pci: rPci, usb: rUsb)
print("r_wifi=" + (rLines.first { $0.hasPrefix("wifi:") } ?? ""))
print("r_bt=" + (rLines.first { $0.hasPrefix("bluetooth:") } ?? ""))
// no Wi-Fi interface known to the profiler: the ids still say what the hardware is
let rNoIf = ReachedDesktop.featureLines(profiler: "{\"SPAirPortDataType\":[{}],\"SPBluetoothDataType\":[{}]}", hid: "", showloaded: "", defaultRoute: "", pci: rPci, usb: rUsb)
print("r_noif=" + (rNoIf.first { $0.hasPrefix("wifi:") } ?? ""))
let rNone = ReachedDesktop.featureLines(profiler: fProfiler, hid: fHid, showloaded: fLoaded, defaultRoute: "", pci: rGpuOnly, usb: "")
print("r_none=" + (rNone.first { $0.hasPrefix("wifi:") } ?? "") + "|" + (rNone.first { $0.hasPrefix("bluetooth:") } ?? ""))
// P1: the Voodoo trackpad simulator is a touchpad and not a pointer; the plain fixture's line is unchanged
let vHid = """
<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><array>
<dict><key>PrimaryUsagePage</key><integer>1</integer><key>PrimaryUsage</key><integer>6</integer><key>Transport</key><string>PS2</string></dict>
<dict><key>PrimaryUsagePage</key><integer>1</integer><key>PrimaryUsage</key><integer>2</integer><key>Transport</key><string>I2C</string><key>SerialNumber</key><string>Voodoo Magic Trackpad 2 Simulator</string></dict>
</array></plist>
"""
let vLines = ReachedDesktop.featureLines(profiler: fProfiler, hid: vHid, showloaded: "", defaultRoute: "")
print("v_input=" + (vLines.first { $0.hasPrefix("input:") } ?? ""))
print("v_drivers=" + ReachedDesktop.inputDriversLine(ioreg: "+-o VoodooInput  <class VoodooInput, id 0x1>\n+-o X <class VoodooI2CHIDDevice, id 0x2>\n+-o Y <class VoodooI2CHIDDevice, id 0x3>"))
// P1 sleep line: pmset settings, a lid, and the reason words of the last wake and the sleep before it
let slPmset = " standby              1\n hibernatemode        3\n sleep                1\n"
let slLog = "2026-12-01 10:00:00 +0000 Sleep               Entering Sleep state due to 'Clamshell Sleep':TCPKeepAlive=active Using AC (Charge:100%)\n2026-12-01 10:30:00 +0000 Wake                Wake from Normal Sleep [CDNVA] : due to EC.LidOpen/Lid Open Using AC (Charge:100%) 1800 secs\n"
print("v_sleep=" + ReachedDesktop.sleepLine(pmset: slPmset, clamshell: "  | \"AppleClamshellState\" = No", log: slLog))
print("v_sleep_none=" + ReachedDesktop.sleepLine(pmset: slPmset, clamshell: "", log: "2026-12-01 Assertions  PID 1\n"))
print("v_sleep_unknown=" + ReachedDesktop.sleepLine(pmset: "", clamshell: "", log: ""))
// A7: audio-class PCI functions with their class; a hidden controller (0401) and an NVIDIA HDMI function (0403)
let aPci = """
<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><array>
<dict><key>class-code</key><data>AAEEAA==</data><key>vendor-id</key><data>hoAAAA==</data><key>device-id</key><data>ylEAAA==</data></dict>
<dict><key>class-code</key><data>AAMEAA==</data><key>vendor-id</key><data>3hAAAA==</data><key>device-id</key><data>iyIAAA==</data></dict>
<dict><key>class-code</key><data>AAADAA==</data><key>vendor-id</key><data>3hAAAA==</data><key>device-id</key><data>iyIAAA==</data></dict>
</array></plist>
"""
print("a_funcs=" + ReachedDesktop.audioFunctionsLine(pci: aPci))
print("a_none=" + ReachedDesktop.audioFunctionsLine(pci: rGpuOnly))
print("a_unknown=" + ReachedDesktop.audioFunctionsLine(pci: ""))
// section 9: backlight control, and battery cycles/health when the profiler has them
print("bl_yes=" + ReachedDesktop.brightnessLine(backlight: "+-o AppleBacklightDisplay  <class AppleBacklightDisplay>", params: "", control: "+-o Root"))
print("bl_params=" + ReachedDesktop.brightnessLine(backlight: "", params: "| \"IODisplayParameters\" = {\"brightness\"={\"min\"=0}}", control: "+-o Root"))
print("bl_no=" + ReachedDesktop.brightnessLine(backlight: "", params: "", control: "+-o Root"))
print("bl_unknown=" + ReachedDesktop.brightnessLine(backlight: "", params: "", control: ""))
let bProf = "{\"SPPowerDataType\":[{\"_name\":\"spbattery_information\",\"sppower_battery_charge_info\":{\"sppower_battery_state_of_charge\":80},\"sppower_battery_health_info\":{\"sppower_battery_cycle_count\":212,\"sppower_battery_health\":\"Good\",\"sppower_battery_health_maximum_capacity\":\"91%\"}}]}"
let bPlain = "{\"SPPowerDataType\":[{\"_name\":\"spbattery_information\",\"sppower_battery_charge_info\":{\"sppower_battery_state_of_charge\":80}}]}"
let bNone = "{\"SPPowerDataType\":[{\"_name\":\"sppower_information\"}]}"
func batLine(_ p: String) -> String { ReachedDesktop.featureLines(profiler: p, hid: "", showloaded: "", defaultRoute: "").first { $0.hasPrefix("battery:") } ?? "" }
print("bat_health=" + batLine(bProf))
print("bat_plain=" + batLine(bPlain))
print("bat_none=" + batLine(bNone))
// A5: two codecs, one with a subsystem id
let cCodec2 = """
<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><array>
<dict><key>IOHDACodecVendorID</key><integer>283904151</integer><key>IOHDACodecSubsystemID</key><integer>272860824</integer></dict>
<dict><key>IOHDACodecVendorID</key><integer>284033024</integer></dict>
</array></plist>
"""
print("c_line=\(ReachedDesktop.audioHardwareLine(pci: hPci, codecs: cCodec2))")
print("c_diag=" + ReachedDesktop.audioDriverLines(ioreg: "+-o NMXAudio  <class NMXAudio, id 0x1, registered>\n    | \"nmx-hda-diag\" = \"codec 10ec:0897 pins 6 pcm 2\"\n", log: "").replacingOccurrences(of: "\n", with: "|"))
print("h_line=\(ReachedDesktop.audioHardwareLine(pci: hPci, codecs: hCodec))")
let hPciDsp = """
<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><array>
<dict><key>class-code</key><data>AAEEAA==</data><key>vendor-id</key><data>hoAAAA==</data><key>device-id</key><data>ylEAAA==</data></dict>
</array></plist>
"""
print("h_dsp=\(ReachedDesktop.audioHardwareLine(pci: hPciDsp, codecs: ""))")
print("h_nocodec=\(ReachedDesktop.audioHardwareLine(pci: hPci, codecs: ""))")
print("h_empty=\(ReachedDesktop.audioHardwareLine(pci: "", codecs: ""))")
let dPci = """
<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><array>
<dict><key>class-code</key><data>AAADAA==</data><key>vendor-id</key><data>hoAAAA==</data><key>device-id</key><data>ZkYAAA==</data><key>IORegistryEntryChildren</key><array><dict><key>IOObjectClass</key><string>NVRMFBClaim</string></dict><dict><key>IOObjectClass</key><string>NVRM</string></dict><dict><key>IOObjectClass</key><string>NVAccel</string></dict><dict><key>IOObjectClass</key><string>NVDADeviceControl</string></dict></array></dict>
<dict><key>class-code</key><data>AAADAA==</data><key>vendor-id</key><data>AhAAAA==</data><key>device-id</key><data>0HoAAA==</data></dict>
<dict><key>class-code</key><data>AAMEAA==</data><key>vendor-id</key><data>hoAAAA==</data><key>device-id</key><data>0HoAAA==</data></dict>
</array></plist>
"""
print("d_line=\(ReachedDesktop.displayAdaptersLine(pci: dPci))")
print("d_empty=\(ReachedDesktop.displayAdaptersLine(pci: ""))")
let nReg = "+-o NMXAudio  <class NMXAudio, id 0x1, registered>\n    | \"nullmoth-audio-state\" = \"parked: the last boot stopped while audio was starting\"\n  +-o NMXAudioEngine  <class NMXAudioEngine, id 0x2, registered>\n"
let nLog = "Timestamp               Ty Process\n2026-:00.0 Df kernel[0:1] (NMXAudio) NMXAudio: no driver took 8086:46a6\n2026-:00.1 Df kernel[0:1] (IOGraphics) unrelated line\n"
print("n_none=" + ReachedDesktop.audioDriverLines(ioreg: "", log: "").replacingOccurrences(of: "\n", with: "|"))
print("n_nolog=" + ReachedDesktop.audioDriverLines(ioreg: "", log: nLog).replacingOccurrences(of: "\n", with: "|"))
print("n_park=" + ReachedDesktop.audioDriverLines(ioreg: nReg, log: nLog).replacingOccurrences(of: "\n", with: "|"))
print("e_uploads=\(uploads.count)")
print("e_upload_files=" + (uploads.last ?? []).joined(separator: "|"))
// NVRM state line: a started NVRM that named its card, one claimed but still holding the boot with no name, a card NVRM
// never claimed, and an Intel GPU beside it that must not be counted.
let pciNamed = """
+-o GFX0@0  <class IOPCIDevice, id 0x1, registered>
    {
      "vendor-id" = <de100000>
      "class-code" = <00000300>
      "nvrm-claimed" = Yes
      "model" = <"NVIDIA GeForce RTX 2060">
    }
+-o IGPU@2  <class IOPCIDevice, id 0x2, registered>
    {
      "vendor-id" = <86800000>
      "class-code" = <00000300>
      "model" = <"Intel UHD Graphics 630">
    }
"""
let pciUnnamed = """
+-o GFX0@0  <class IOPCIDevice, id 0x1, registered>
    {
      "vendor-id" = <de100000>
      "class-code" = <00000300>
      "nvrm-claimed" = Yes
    }
"""
let pciUnclaimed = """
+-o GFX0@0  <class IOPCIDevice, id 0x1, registered>
    {
      "vendor-id" = <de100000>
      "class-code" = <00020300>
    }
"""
let pciBar = """
+-o GFX0@0  <class IOPCIDevice, id 0x1, registered>
    {
      "vendor-id" = <de100000>
      "class-code" = <00000300>
      "nvrm-claimed" = Yes
      "model" = <"NVIDIA GeForce RTX 4060">
      "nvrm-bar1-mb" = 256
      "nvrm-bar1-firmware-mb" = 256
      "nvrm-rebar" = "off"
      "nvrm-above-4g" = "no"
    }
"""
let nvrmUp = """
+-o NVRM  <class NVRM, id 0x3, registered, matched, active, busy 0>
    {
      "nvrm-autogo" = "up"
      "nvrm-boot-hold" = "RELEASED (display armed)"
    }
"""
let nvrmHolding = """
+-o NVRM  <class NVRM, id 0x3, registered, matched, active, busy 1>
    {
      "nvrm-autogo" = "scheduled"
      "nvrm-boot-hold" = "holding"
    }
"""
print("s_up=" + ReachedDesktop.nvrmStateLine(nvrm: nvrmUp, pci: pciNamed))
print("s_hold=" + ReachedDesktop.nvrmStateLine(nvrm: nvrmHolding, pci: pciUnnamed))
print("s_none=" + ReachedDesktop.nvrmStateLine(nvrm: "", pci: pciUnclaimed))
print("s_bar=" + ReachedDesktop.nvrmStateLine(nvrm: nvrmUp, pci: pciBar))
// a slow tool is cut off and reads as unknown; a quick one is read whole
let bT0 = Date()
let bSlow = ReachedDesktop.shBounded("/bin/sleep", ["30"], seconds: 1)
print("b_slow=\(bSlow.isEmpty)|\(Date().timeIntervalSince(bT0) < 5)")
print("b_fast=" + ReachedDesktop.shBounded("/bin/echo", ["hi"], seconds: 5).trimmingCharacters(in: .whitespacesAndNewlines))
// FLD-U1: a refused upload is retried with backoff; anything else is final. The attempts are a scripted sequence.
func scripted(_ answers: [(String?, String?, Int?)], slept: inout [TimeInterval], calls: inout Int) -> (String?, String?) {
    var i = 0, c = 0
    var waits: [TimeInterval] = []
    let r = retryingUpload(URLRequest(url: URL(string: "https://example.invalid/")!), sha: "x", backoff: [30, 120, 600],
                           sleep: { waits.append($0) }, attempt: { _, _ in c += 1; let a = answers[min(i, answers.count - 1)]; i += 1; return a })
    slept = waits; calls = c
    return r
}
var uSlept: [TimeInterval] = [], uCalls = 0
let u503then200 = scripted([(nil, "busy", 503), (nil, "busy", 503), ("id1", nil, 200)], slept: &uSlept, calls: &uCalls)
print("u_ok=\(u503then200.0 ?? "nil")|\(uCalls)|\(uSlept.map { Int($0) })")
let u429 = scripted([(nil, "slow down", 429), ("id2", nil, 200)], slept: &uSlept, calls: &uCalls)
print("u_429=\(u429.0 ?? "nil")|\(uCalls)|\(uSlept.map { Int($0) })")
let uAlways = scripted([(nil, "full", 507)], slept: &uSlept, calls: &uCalls)
print("u_always=\(uAlways.0 ?? "nil")|\(uCalls)|\(uSlept.map { Int($0) })|\(uAlways.1 ?? "")")
let u400 = scripted([(nil, "bad report", 400)], slept: &uSlept, calls: &uCalls)
print("u_400=\(u400.0 ?? "nil")|\(uCalls)|\(uSlept.map { Int($0) })|\(u400.1 ?? "")")
let uNet = scripted([(nil, "offline", nil)], slept: &uSlept, calls: &uCalls)
print("u_net=\(uNet.0 ?? "nil")|\(uCalls)|\(uSlept.count)")
'''.replace("//RETRY_SLICE//", RETRY_SLICE)

try:
    with tempfile.TemporaryDirectory() as home:
        d = pathlib.Path(home)
        (d / "main.swift").write_text(harness)
        exe = d / "t"
        subprocess.run(["xcrun", "swiftc", "-Onone", str(ROOT / "Sources/ReachedDesktop.swift"), str(ROOT / "Sources/ReachedDesktopHardware.swift"), str(ROOT / "Sources/StateFile.swift"), str(ROOT / "Sources/SoftFail.swift"), str(d / "main.swift"),
                        "-o", str(exe)], check=True, capture_output=True, timeout=600)
        out = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120,
                             env={"HOME": str(d), "PATH": "/usr/bin:/bin"})
        vals = dict(line.split("=", 1) for line in out.stdout.splitlines() if "=" in line)
        arm("(a) no consent: no login item is written", vals.get("a_agent") == "false", out.stdout + out.stderr)
        arm("NVRM state: a started NVRM that named its card says so, and the Intel GPU beside it is not counted",
            vals.get("s_up") == "NVRM state: started, NVIDIA cards 1, claimed 1, model published 1, autogo up, "
            "boot hold RELEASED (display armed)", vals.get("s_up", ""))
        arm("NVRM state: a claimed card still in the boot hold shows no model and the hold",
            vals.get("s_hold") == "NVRM state: started, NVIDIA cards 1, claimed 1, model published 0, autogo scheduled, "
            "boot hold holding", vals.get("s_hold", ""))
        arm("NVRM state: a 3D-class card NVRM never claimed reads as not in the registry, claimed 0",
            vals.get("s_none") == "NVRM state: not in the registry, NVIDIA cards 1, claimed 0, model published 0, autogo -, "
            "boot hold -", vals.get("s_none", ""))
        arm("NVRM state: the BAR window facts ride on the line, so a small-BAR slow start is read from one report",
            vals.get("s_bar") == "NVRM state: started, NVIDIA cards 1, claimed 1, model published 1, autogo up, boot hold RELEASED (display armed); "
            "BAR1 256 MB (firmware 256 MB), Resizable BAR off, Above 4G no", vals.get("s_bar", ""))
        arm("(j) the sleep line gives hibernatemode, standby, the lid and the reason words only",
            vals.get("v_sleep") == "sleep: hibernatemode 3, standby 1, lid yes, last wake: EC.LidOpen/Lid Open; previous sleep: Clamshell Sleep",
            vals.get("v_sleep", ""))
        arm("(j) no sleep in the log says so; an empty tool says unknown",
            vals.get("v_sleep_none") == "sleep: hibernatemode 3, standby 1, lid no, no sleep yet this boot"
            and vals.get("v_sleep_unknown") == "sleep: hibernatemode unknown, standby unknown, lid unknown, unknown",
            vals.get("v_sleep_none", "") + " | " + vals.get("v_sleep_unknown", ""))
        arm("(a) no consent: no state is written", vals.get("a_state") == "false")
        arm("(b) consent: the login item is written", vals.get("b_armerr") == "" and vals.get("b_agent") == "true",
            vals.get("b_armerr", ""))
        arm("(b) the login item runs the reached-desktop report", vals.get("b_flag") == "true")
        arm("(b) consent is recorded and the try count starts at zero",
            vals.get("b_consent") == "true" and vals.get("b_tries") == "0")
        arm("(b) one successful send removes the login item and its state",
            vals.get("b_rc") == "0" and vals.get("b_agent_after") == "false" and vals.get("b_state_after") == "false")
        # (c) the item survives the first maxTries-1 failures and is gone on the last
        max_tries = int(vals.get("c_max", "0"))
        steps = [s.split(",") for s in vals.get("c_traj", "").split("|") if s]
        shaped = len(steps) == max_tries and max_tries >= 2
        arm("(c) a failed send returns non-zero every time", shaped and all(s[1] == "1" for s in steps),
            vals.get("c_traj", ""))
        arm("(c) the login item is kept through the first tries", shaped and all(s[2] == "true" for s in steps[:-1]),
            vals.get("c_traj", ""))
        arm("(c) after the bounded number of tries it removes itself", shaped and steps[-1][2] == "false",
            vals.get("c_traj", ""))
        # (d) the report text: one hash line per component, 64 hex chars (or "(not present)"), the version, the modes
        import base64, re  # noqa: E401
        text = base64.b64decode(vals.get("d_summary", "")).decode("utf-8", "replace")
        hashes = dict(re.findall(r"^installed ([A-Za-z]+): (.+)$", text, re.M))
        arm("(d) every component has an 'installed <name>:' line",
            sorted(hashes) == ["NVAccel", "NVMTLDriver", "NVRM", "NVRMAGDC", "NVRMFB"], str(sorted(hashes)))
        arm("(d) an installed binary's line is its SHA-256, 64 hex chars",
            all(re.fullmatch(r"[0-9a-f]{64}", hashes.get(n, "")) for n in ("NVRM", "NVAccel", "NVRMFB", "NVMTLDriver")),
            str(hashes))
        arm("(d) a component that is not on disk says so instead of a hash", hashes.get("NVRMAGDC") == "(not present)")
        arm("(d) the recorded driver version has its line", re.search(r"^driver-version: .+$", text, re.M) is not None)
        modes = re.search(r"^display modes: (.+)$", text, re.M)
        arm("(d) the display modes line is present and well formed",
            modes is not None and (modes.group(1).startswith("(no ") or
                                   re.fullmatch(r"(\d+x\d+ @ (\d+(\.\d+)? Hz|unknown Hz))(; \d+x\d+ @ (\d+(\.\d+)? Hz|unknown Hz))*", modes.group(1))),
            modes.group(1) if modes else text[-200:])
        # (e) the driver files ride along only when the driver did not come up
        arm("(e) a clean summary has no failure signs", vals.get("e_clean_signs") == "0")
        arm("(e) a kernel still running an older driver than the one on disk is a failure sign, and only that kext",
            vals.get("e_stale_signs") == "NVRM stale", vals.get("e_stale_signs", ""))
        arm("(e) a failed summary names what did not come up",
            vals.get("e_failed_signs") == "no Metal device,driver not loaded,NVRM missing", vals.get("e_failed_signs", ""))
        arm("(e) a Mac started with -nvoff names the park beside what did not come up (2.7.1)",
            vals.get("e_parked_signs") == "no Metal device,driver not loaded,NVRM missing,parked by -nvoff", vals.get("e_parked_signs", ""))
        arm("(e) a boot argument that only starts with -nvoff is not read as parked",
            "parked" not in vals.get("e_notparked_signs", "x parked"), vals.get("e_notparked_signs", ""))
        arm("(e) a clean summary does not run the collector and attaches nothing",
            vals.get("e_clean_calls") == "0" and vals.get("e_clean_files") == "0")
        arm("(e) a failed summary runs the collector once", vals.get("e_failed_calls") == "1", vals.get("e_failed_calls", ""))
        arm("(e) and attaches the driver files and the WindowServer crash reports, nothing else",
            vals.get("e_failed_files") == "driver-crash-window.txt,driver-kernel-log.txt,driver-plugin-log.txt,driver-state.txt,"
                                          "macos-WindowServer-2026-10-17-010203.ips", vals.get("e_failed_files", ""))
        up = vals.get("e_upload_files", "").split("|")
        arm("(e) the failed report goes up as one batch: the summary first, then the driver files",
            vals.get("e_uploads") == "1" and up[:1] == ["reached-desktop.txt"] and "driver-state.txt" in up and "driver-plugin-log.txt" in up, str(up))
        arm("(e) its notes keep the reached-desktop tag and say what did not come up",
            up[-1].startswith("reached desktop; ") and "driver did not come up: no Metal device, driver not loaded, NVRM missing" in up[-1], up[-1])
        arm("(e) the report counts as sent when the summary itself was confirmed", vals.get("e_report_ok") == "true")
        # (f) one line per part of the machine, facts only
        f = base64.b64decode(vals.get("f_lines", "")).decode("utf-8", "replace")
        want = ["audio: 2 output device(s): NVIDIA (0x00ad) (HDMI/DP 8ch); Realtek ALC897 (Rear Analog)",
                "wifi: off (wifi (0x8086, 0x0AAA)) ids=unknown", "bluetooth: on (THIRD_PARTY_DONGLE, USB) id=unknown",
                "network: default route via Ethernet; 1 Ethernet interface(s)",
                "input: 1 keyboard(s), 0 pointer(s), 1 touchpad(s) (I2C 1, USB 1)", "battery: none",
                "third-party kexts loaded: as.vit9696.Lilu (1.7.3), com.nullmoth.NVRM (2.5.2)"]
        arm("(f) audio, Wi-Fi, Bluetooth, network, input, battery and loaded kexts each get their line",
            f.splitlines() == want, f)
        arm("(f) no network name, address, paired device or user-named audio device leaves the machine",
            not any(x in f for x in ("PRIVATE-", "192.0.2.", "AA:BB")), f)
        e = base64.b64decode(vals.get("f_empty", "")).decode("utf-8", "replace")
        arm("(f) a machine where the tools answer nothing reads unknown, never 'none' or 'no device'",
            all(l.endswith(": unknown") for l in e.splitlines()) and len(e.splitlines()) == 7, e)
        arm("(f) no audio output is said plainly", vals.get("f_noaudio") == "audio: NO output device", vals.get("f_noaudio", ""))
        arm("(f) WhateverXe loaded with its graphics package says installed and names it",
            vals.get("f_xe_with") == "WhateverXe graphics package: installed (org.b00t0x.WhateverXe.Graphics)", vals.get("f_xe_with", ""))
        arm("(f) WhateverXe loaded without its graphics package says not installed",
            vals.get("f_xe_without") == "WhateverXe graphics package: not installed", vals.get("f_xe_without", ""))
        arm("(f) no WhateverXe loaded: no WhateverXe line at all", vals.get("f_xe_none") == "no", vals.get("f_xe_none", ""))
        arm("(f) the summary carries the feature lines", "for line in featureLines()" in summ)
        arm("(g) the audio hardware line names each HD-audio controller, its layout-id and the attached codecs",
            vals.get("h_line") == "audio hardware: HDA 8086:7AD0 (layout-id 11), 10DE:22AD (no layout-id); codecs 10EC:0897",
            vals.get("h_line", ""))
        arm("(g) no codec attached is said plainly", vals.get("h_nocodec", "").endswith("; codecs none attached"), vals.get("h_nocodec", ""))
        arm("(g) a class 0401 function is listed apart from the HD-audio controllers",
            vals.get("h_dsp") == "audio hardware: no HD-audio controller; DSP-mode functions 8086:51CA (class 0401); codecs none attached",
            vals.get("h_dsp", ""))
        arm("(g) no ioreg answer reads unknown", vals.get("h_empty") == "audio hardware: unknown", vals.get("h_empty", ""))
        arm("(i) a Wi-Fi card and a Bluetooth dongle show the ids the registry holds, beside the profiler's own text",
            vals.get("r_wifi") == "wifi: off (wifi (0x8086, 0x0AAA)) ids=8086:0AAA/8086:0094"
            and vals.get("r_bt") == "bluetooth: on (THIRD_PARTY_DONGLE, USB) id=0489:e111/8086:51CA", (vals.get("r_wifi", ""), vals.get("r_bt", "")))
        arm("(i) with no Wi-Fi interface the ids still name the card", vals.get("r_noif") == "wifi: no Wi-Fi interface ids=8086:0AAA/8086:0094", vals.get("r_noif", ""))
        arm("(i) a machine with no radio says ids=none, never silently omits it",
            vals.get("r_none") == "wifi: off (wifi (0x8086, 0x0AAA)) ids=none|bluetooth: on (THIRD_PARTY_DONGLE, USB) id=none", vals.get("r_none", ""))
        arm("(i) a USB serial number does not leave the machine", "PRIVATE-SERIAL" not in vals.get("r_bt", "") + vals.get("r_wifi", ""))
        arm("(j) the Voodoo trackpad simulator counts as a touchpad, not a pointer, and is named",
            vals.get("v_input") == "input: 1 keyboard(s), 0 pointer(s), 1 touchpad(s) (I2C 1, PS2 1) [voodoo trackpad 1]", vals.get("v_input", ""))
        arm("(j) the input drivers line counts each Voodoo class",
            vals.get("v_drivers") == "input drivers: VoodooInput bound 1, VoodooI2CHIDDevice 2, VoodooPS2TrackpadDevice 0", vals.get("v_drivers", ""))
        arm("(j) the sleep line gives hibernatemode, standby, the lid and the reason words only",
            vals.get("v_sleep") == "sleep: hibernatemode 3, standby 1, lid yes, last wake: EC.LidOpen/Lid Open; previous sleep: Clamshell Sleep",
            vals.get("v_sleep", ""))
        arm("(j) no sleep in the log says so; an empty tool says unknown",
            vals.get("v_sleep_none") == "sleep: hibernatemode 3, standby 1, lid no, no sleep yet this boot"
            and vals.get("v_sleep_unknown") == "sleep: hibernatemode unknown, standby unknown, lid unknown, unknown",
            vals.get("v_sleep_none", "") + " | " + vals.get("v_sleep_unknown", ""))
        arm("(k) audio functions lists each audio-class PCI function with its class",
            vals.get("a_funcs") == "audio functions: 8086:51CA 0401, 10DE:228B 0403", vals.get("a_funcs", ""))
        arm("(k) no audio function is none; no ioreg answer is unknown",
            vals.get("a_none") == "audio functions: none" and vals.get("a_unknown") == "audio functions: unknown",
            vals.get("a_none", "") + " | " + vals.get("a_unknown", ""))
        arm("(l) the brightness line says yes for a backlight class or a brightness parameter, no for neither",
            vals.get("bl_yes") == "brightness: backlight control yes" and vals.get("bl_params") == "brightness: backlight control yes"
            and vals.get("bl_no") == "brightness: backlight control no", vals.get("bl_yes", "") + " | " + vals.get("bl_no", ""))
        arm("(l) a registry that answers nothing is brightness unknown, not no",
            vals.get("bl_unknown") == "brightness: unknown", vals.get("bl_unknown", ""))
        arm("(l) battery cycles and health are added only when the profiler carries them",
            vals.get("bat_health") == "battery: present, cycles 212, health 91%" and vals.get("bat_plain") == "battery: present"
            and vals.get("bat_none") == "battery: none", vals.get("bat_health", "") + " | " + vals.get("bat_plain", "") + " | " + vals.get("bat_none", ""))
        arm("(k) two codecs print their ids and a subsystem id when the registry carries one",
            vals.get("c_line") == "audio hardware: HDA 8086:7AD0 (layout-id 11), 10DE:22AD (no layout-id); codecs 10EC:0897 sub 1043:8698, 10EE:0000",
            vals.get("c_line", ""))
        arm("(k) the driver's codec diagnosis string rides in the audio driver lines",
            "nmx-hda-diag: codec 10ec:0897 pins 6 pcm 2" in vals.get("c_diag", ""), vals.get("c_diag", ""))
        arm("(k) the summary carries the new lines",
            all(x in summ for x in ("audioFunctionsLine()", "inputDriversLine()", "sleepLine()")))
        arm("(m) a tool that outlasts its bound is cut off and reads empty (unknown) within seconds, not 30",
            vals.get("b_slow") == "true|true", vals.get("b_slow", ""))
        arm("(m) a quick tool is read whole", vals.get("b_fast") == "hi", vals.get("b_fast", ""))
        arm("(l) a 503 answered twice and then 200 is one successful send, after waiting 30 s then 120 s",
            vals.get("u_ok") == "id1|3|[30, 120]", vals.get("u_ok", ""))
        arm("(l) a 429 is retried too", vals.get("u_429") == "id2|2|[30]", vals.get("u_429", ""))
        arm("(l) a refusal that never clears stops after the third retry and says the report is kept",
            vals.get("u_always", "").startswith("nil|4|[30, 120, 600]|full (HTTP 507, retried; the report is kept"), vals.get("u_always", ""))
        arm("(l) a 400 is final: one attempt, no waiting", vals.get("u_400") == "nil|1|[]|bad report", vals.get("u_400", ""))
        arm("(l) a network error with no HTTP status is not retried here", vals.get("u_net") == "nil|1|0", vals.get("u_net", ""))
        arm("(l) all three uploaders send through the retrying path",
            all("uploadWithRetry(" in t for t in (src, main_saved, tester)), "")
        arm("(g) the summary carries the audio hardware line", "audioHardwareLine()" in summ)
        arm("(i) display adapters name every class 03 function and whether anything attached; audio is not counted",
            vals.get("d_line") == "display adapters: 8086:4666 (driver attached: NVRMFBClaim, NVRM, NVAccel, NVDADeviceControl), 1002:7AD0 (nothing attached)", vals.get("d_line", ""))
        arm("(i) no ioreg answer reads unknown", vals.get("d_empty") == "display adapters: unknown", vals.get("d_empty", ""))
        arm("(i) the summary carries the display adapters line", "displayAdaptersLine()" in summ)
        arm("(h) NMXAudio not on any controller is said plainly",
            vals.get("n_none") == "audio driver (NMXAudio): not attached to any controller|", vals.get("n_none", ""))
        arm("(h) a machine where NMXAudio attached to nothing still reports the controller the driver refused",
            vals.get("n_nolog") == "audio driver (NMXAudio): not attached to any controller|  NMXAudio) NMXAudio: no driver took 8086:46a6|",
            vals.get("n_nolog", ""))
        arm("(h) a parked NMXAudio says why, counts its engines and keeps its own kernel lines only",
            vals.get("n_park") == "audio driver (NMXAudio): attached, parked: the last boot stopped while audio was starting, "
                                  "1 engine(s)|  NMXAudio) NMXAudio: no driver took 8086:46a6|", vals.get("n_park", ""))
        arm("(h) the summary carries the audio driver lines", "audioDriverLines()" in summ)
except subprocess.CalledProcessError as e:
    arm("the behaviour harness compiles", False, (e.stderr or b"").decode()[:600])
except FileNotFoundError:
    arm("the Swift toolchain is available for the behaviour harness", False)

print(f"{fails} failed")
sys.exit(1 if fails else 0)
