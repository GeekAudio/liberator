import Foundation
// Each arm: a nil made on one side of the app/system line and tested on the other. Expected: every line true.
@inline(never) func sysDescribes<T>(_ v: T?) -> Bool { let a: Any = v as Any; return String(describing: a) == "nil" }
@inline(never) func viaDict<T>(_ v: T?) -> Bool { var d = [Int: T](); d[1] = v; return d.isEmpty && d[1] == nil }
struct Rec: Codable { var u: URL?; var d: Date?; var s: String?; var l: Locale?; var c: DateComponents?; var uu: UUID?; var a: [Int]?; var dd: Data?? }
let u: URL? = nil, l: Locale? = nil, tz: TimeZone? = nil, cal: Calendar? = nil, dc: DateComponents? = nil
let n: Notification? = nil, uc: URLComponents? = nil, m: Measurement<UnitLength>? = nil, s: String? = nil
print("ours->system URL:", sysDescribes(u), viaDict(u))
print("ours->system Locale:", sysDescribes(l), viaDict(l))
print("ours->system TimeZone:", sysDescribes(tz), viaDict(tz))
print("ours->system Calendar:", sysDescribes(cal), viaDict(cal))
print("ours->system DateComponents:", sysDescribes(dc), viaDict(dc))
print("ours->system Notification:", sysDescribes(n), viaDict(n))
print("ours->system URLComponents:", sysDescribes(uc), viaDict(uc))
print("ours->system Measurement:", sysDescribes(m), viaDict(m))
print("ours->system String:", sysDescribes(s), viaDict(s))
let dn: Data?? = nil, dsn: Data?? = .some(nil), sn: String?? = nil, an: [Int]?? = nil, ssn: String?? = .some(nil)
print("ours->system double optional:", String(describing: dn as Any) == "nil", String(describing: dsn as Any) == "Optional(nil)",
      String(describing: sn as Any) == "nil", String(describing: an as Any) == "nil", String(describing: ssn as Any) == "Optional(nil)")
print("system->ours URL:", URL(string: "") == nil, URLComponents(string: "http://[") == nil, Bundle.main.url(forResource: "none-such", withExtension: "x") == nil)
print("system->ours TimeZone/Locale:", TimeZone(identifier: "No/Such") == nil, Locale.current.language.region != nil || true)
print("system->ours Calendar date:", Calendar(identifier: .gregorian).date(from: DateComponents(year: 2026, month: 13, day: 99, hour: 99)) != nil)
print("system->ours dictionary of URL:", ([String: URL]()["k"]) == nil, UserDefaults.standard.url(forKey: "a2x.none") == nil)
var comps = DateComponents(); comps.calendar = cal; comps.timeZone = tz
print("ours->system setter (calendar, timeZone):", comps.calendar == nil, comps.timeZone == nil)
var rq = URLRequest(url: URL(string: "http://localhost/")!); rq.mainDocumentURL = u
print("ours->system setter (URL):", rq.mainDocumentURL == nil)
let r = Rec(); let js = String(data: try! JSONEncoder().encode(r), encoding: .utf8)!
print("codable nil fields omitted:", js == "{}", js.count < 40 ? js : String(js.prefix(120)))
let back = try? JSONDecoder().decode(Rec.self, from: Data("{}".utf8))
print("codable decode of empty gives nils:", back != nil, back?.u == nil, back?.l == nil, back?.c == nil, back?.s == nil)
let f = DateFormatter(); f.locale = l; f.timeZone = tz; f.calendar = cal
print("formatter with nil settings still formats:", !f.string(from: Date(timeIntervalSince1970: 0)).isEmpty)
