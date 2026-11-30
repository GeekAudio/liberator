import AppKit
import WebKit

final class Probe: NSObject, WKNavigationDelegate, WKScriptMessageHandler {
    let web: WKWebView
    let script: String
    var result: Int32?

    init(resource: URL, catalog: URL, checks: URL, language: String, width: CGFloat, page: String) throws {
        let configuration = WKWebViewConfiguration()
        let strings = language == "en" ? [:] : try JSONDecoder().decode([String: String].self, from: Data(contentsOf: catalog))
        let settings = try JSONSerialization.data(withJSONObject: ["language": language, "strings": strings])
        configuration.userContentController.addUserScript(WKUserScript(source: "window.liberatorLocalization = " + String(decoding: settings, as: UTF8.self), injectionTime: .atDocumentStart, forMainFrameOnly: true))
        if page == "settings" {
            let driverCatalog = try String(contentsOf: resource.appendingPathComponent("settings_catalog.json"), encoding: .utf8)
            configuration.userContentController.addUserScript(WKUserScript(source: "window.testDriverSettings = " + driverCatalog,
                injectionTime: .atDocumentStart, forMainFrameOnly: true))
        }
        script = try String(contentsOf: checks, encoding: .utf8)
        web = WKWebView(frame: NSRect(x: 0, y: 0, width: width, height: 760), configuration: configuration)
        super.init()
        configuration.userContentController.add(self, name: page == "settings" ? "nmset" : "nm")
        web.navigationDelegate = self
        web.loadFileURL(resource.appendingPathComponent(page + ".html"), allowingReadAccessTo: resource)
    }

    func userContentController(_ userContentController: WKUserContentController, didReceive message: WKScriptMessage) {}
    func webView(_ webView: WKWebView, didFinish navigation: WKNavigation!) {
        Task { @MainActor in
            do {
                let value = try await webView.callAsyncJavaScript(script, arguments: [:], in: nil, contentWorld: .page)
                print(value ?? "OK")
                self.result = 0
            } catch {
                print(error)
                self.result = 1
            }
        }
    }
}

let args = CommandLine.arguments
guard (4...5).contains(args.count), let width = Int(args[3]), width > 0,
      args.count == 4 || args[4] == "settings" else {
    print("Usage: text-layout-test <mac source directory> <en|zh-Hans|zh-Hant> <width> [settings]")
    exit(64)
}
_ = NSApplication.shared
let root = URL(fileURLWithPath: args[1])
let lang = args[2]
let page = args.count == 5 ? args[4] : "index"
let probe = try Probe(resource: root.appendingPathComponent("Resources"),
                      catalog: root.appendingPathComponent("Localizations/\(lang).lproj/Interface.json"),
                      checks: root.appendingPathComponent("tests/text_layout/" + (page == "settings" ? "settings.js" : "checks.js")),
                      language: lang, width: CGFloat(width), page: page)
let deadline = Date().addingTimeInterval(18)
while probe.result == nil && Date() < deadline {
    _ = RunLoop.main.run(mode: .default, before: Date().addingTimeInterval(0.05))
}
if probe.result == nil { print("WebKit probe timed out") }
exit(probe.result ?? 1)
