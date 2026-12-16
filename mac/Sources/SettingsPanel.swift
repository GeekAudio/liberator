import AppKit
import WebKit

/// The "Driver settings" window: the display, performance and GPU facts a Windows control panel shows, over the same catalogue
/// and rules as tools/nullmoth_settings.py (DriverSettings.swift). The page only asks; this file decides. Nothing is written
/// until the user has read the exact change in a native confirmation that the page cannot answer for them, and the write itself
/// is one root command built by DriverSettings.command.
final class SettingsPanel: NSObject, WKScriptMessageHandler {
    static var shared: SettingsPanel?
    private var window: NSWindow?
    private var web: WKWebView?
    private let catalog: DriverSettings.Catalog

    /// Opens the window (or brings it forward). Returns false when the catalogue could not be read.
    @discardableResult static func show() -> Bool {
        if let s = shared { s.window?.makeKeyAndOrderFront(nil); return true }
        guard let res = Bundle.main.resourceURL, let d = try? Data(contentsOf: res.appendingPathComponent("settings_catalog.json")),
              let cat = DriverSettings.load(d) else { return false }
        let s = SettingsPanel(cat); shared = s; s.open(res)
        return true
    }

    private var lock: WebLock?
    private init(_ c: DriverSettings.Catalog) { catalog = c }

    private func open(_ res: URL) {
        let cfg = WKWebViewConfiguration(); cfg.userContentController.add(self, name: "nmset")
        cfg.userContentController.addUserScript(WKUserScript(
            source: L10n.webScript, injectionTime: .atDocumentStart, forMainFrameOnly: true))
        let w = WKWebView(frame: .zero, configuration: cfg)
        lock = WebLock(root: res); w.navigationDelegate = lock   // only the bundled page, see WebLock
        let win = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 760, height: 720), styleMask: [.titled, .closable, .miniaturizable, .resizable],
                           backing: .buffered, defer: false)
        win.title = L10n.text("Driver settings"); win.contentView = w; win.isReleasedWhenClosed = false; win.center()
        win.minSize = NSSize(width: 560, height: 480)
        w.loadFileURL(res.appendingPathComponent("settings.html"), allowingReadAccessTo: res)
        win.makeKeyAndOrderFront(nil)
        window = win; web = w
        NotificationCenter.default.addObserver(forName: NSWindow.willCloseNotification, object: win, queue: .main) { _ in SettingsPanel.shared = nil }
    }

    // MARK: reading the machine
    private func bootArgs() -> String {
        let p = Process(); p.executableURL = URL(fileURLWithPath: "/usr/sbin/nvram"); p.arguments = ["boot-args"]
        let pipe = Pipe(); p.standardOutput = pipe; p.standardError = FileHandle.nullDevice
        guard (try? p.run()) != nil else { return "" }
        let out = String(decoding: pipe.fileHandleForReading.readDataToEndOfFile(), as: UTF8.self); p.waitUntilExit()
        guard let tab = out.firstIndex(of: "\t") else { return "" }
        return out[out.index(after: tab)...].trimmingCharacters(in: .whitespacesAndNewlines)
    }
    private func startedByOpenCore() -> Bool {
        let p = Process(); p.executableURL = URL(fileURLWithPath: "/usr/sbin/nvram"); p.arguments = ["4D1FDA02-38C7-4A6A-9CC6-4BCCA8B30102:opencore-version"]
        let pipe = Pipe(); p.standardOutput = pipe; p.standardError = FileHandle.nullDevice
        do { try p.run() } catch { return false }   // nvram could not be started: treated as no OpenCore, the plain NVRAM write
        let out = String(decoding: pipe.fileHandleForReading.readDataToEndOfFile(), as: UTF8.self); p.waitUntilExit()
        return p.terminationStatus == 0 && out.contains("\t")
    }
    private func confText() -> String { (try? String(contentsOfFile: catalog.confPath, encoding: .utf8)) ?? "" }

    private func current(_ s: DriverSettings.Setting, _ ba: String, _ conf: String) -> String {
        (s.where_ == "bootarg" ? DriverSettings.bootargsGet(ba, s.key) : DriverSettings.confGet(catalog, conf, s.key)) ?? "default"
    }

    private func loadPayload(gpus: [GpuFacts.Gpu]) -> [String: Any] {
        let ba = bootArgs(), conf = confText()
        let list: [[String: Any]] = catalog.settings.map { s in
            var d: [String: Any] = ["id": s.id, "group": s.group, "title": s.title, "help": s.help, "kind": s.kind, "effect": s.effect,
                                    "where": s.where_, "current": current(s, ba, conf)]
            if let v = s.values { d["valueMap"] = v }
            if let r = s.range { d["range"] = [r.0, r.1] }
            return d
        }
        let cards: [[String: Any]] = gpus.map { g in
            ["line": GpuFacts.describe(g), "facts": g.nvrm, "external": g.external]
        }
        return ["settings": list, "gpus": cards, "displays": NSScreen.screens.map { $0.localizedName }, "bootArgsSafe": DriverSettings.bootargsSafe(ba)]
    }

    private func reply(_ event: String, _ data: Any) {
        guard let j = try? JSONSerialization.data(withJSONObject: ["event": event, "data": data]), let s = String(data: j, encoding: .utf8) else { return }
        DispatchQueue.main.async { self.web?.evaluateJavaScript("NMS.on(\(s))") }
    }

    private func describe(_ s: DriverSettings.Setting, _ change: DriverSettings.Change, value: String, updatesOpenCore: Bool) -> String {
        let summary = L10n.text(s.title) + "\n\n" + L10n.format("Set to %@.", L10n.text(value)) + "\n\n"
        switch change {
        case .bootArgs(let line):
            return summary + L10n.format("The Mac's boot arguments will be %@.", line.isEmpty ? L10n.text("(none)") : line)
                + (updatesOpenCore ? " " + L10n.text("OpenCore will also save this setting in its config.plist and keep a backup beside it.") : "")
                + "\n\n" + L10n.text("It takes effect after you restart.")
        case .conf:
            return summary + L10n.format("This writes %@ into the \"my settings\" block of %@, which updates keep.", s.key, catalog.confPath)
                + "\n\n" + L10n.format("It takes effect after: %@.", L10n.text(s.effect))
        }
    }

    // MARK: messages from the page
    func userContentController(_ c: WKUserContentController, didReceive m: WKScriptMessage) {
        guard lock?.trusted(m) == true, let b = m.body as? [String: Any], let act = b["act"] as? String else { return }
        switch act {
        case "load":
            DispatchQueue.global().async { let g = GpuFacts.read(); self.reply("load", self.loadPayload(gpus: g)) }
        case "apply":
            guard let id = b["id"] as? String, let value = b["value"] as? String, let s = catalog.find(id) else { return }
            let ba = bootArgs(), conf = confText()
            let change: DriverSettings.Change
            do { change = try DriverSettings.plan(catalog, s, value, bootArgs: ba, conf: conf) }
            catch DriverSettings.Bad.refused(let why) { reply("result", ["id": id, "ok": false, "message": L10n.text(why)]); return }
            catch { reply("result", ["id": id, "ok": false, "message": "\(error)"]); return }
            let openCoreResources = s.where_ == "bootarg" && startedByOpenCore() ? Bundle.main.resourceURL : nil
            let a = NSAlert(); a.messageText = L10n.text("Change this setting?")
            a.informativeText = describe(s, change, value: value, updatesOpenCore: openCoreResources != nil)
            a.addButton(withTitle: L10n.text("Change")); a.addButton(withTitle: L10n.text("Cancel"))
            guard a.runModal() == .alertFirstButtonReturn else { reply("result", ["id": id, "ok": false, "message": L10n.text("Cancelled. Nothing was changed.")]); return }
            // A display setting is a boot argument. On a Mac started by OpenCore the config's own line is changed too
            // (setup's --display-arg): NVRAM alone is put back to the config's line at the next start.
            var cmd = DriverSettings.command(catalog, change)
            if case .bootArgs = change, let res = openCoreResources {
                var v: String? = nil
                do { v = try DriverSettings.normalize(catalog, s, value) } catch { v = nil }   // plan() above already took this value
                cmd = Privileged.bundleScript(res.appendingPathComponent("nullmoth-setup.sh").path, ["--display-arg", "\(s.key)=\(v ?? "")"])
            }
            let cat = catalog
            let command = cmd
            DispatchQueue.global().async {
                let r = Privileged.run(command, timeout: 5 * 60)
                if let e = r.error { self.reply("result", ["id": id, "ok": false, "message": e]); return }
                // read it back: report what is on the machine, not what we meant to write
                let now = self.current(s, self.bootArgs(), self.confText())
                let expect = (try? DriverSettings.normalize(cat, s, value)) ?? nil
                self.reply("result", ["id": id, "ok": now == (expect ?? "default"),
                                      "message": now == (expect ?? "default")
                                          ? L10n.format("Changed. It takes effect after: %@.", L10n.text(s.where_ == "bootarg" ? "you restart" : s.effect))
                                          : L10n.format("The change did not stick (now %@).", L10n.text(now)),
                                      "current": now])
            }
        default: break
        }
    }
}
