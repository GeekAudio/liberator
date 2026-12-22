import Foundation
// Round trip of a record with optional data fields, the shape Control Center saves.
struct Rec: Codable { var ids: [String]; var a: Data?; var b: Data?; var c: Data? }
func hex(_ d: Data) -> String { d.prefix(8).map { String(format: "%02x", $0) }.joined() }
func bits<T>(_ v: T) -> String { withUnsafeBytes(of: v) { $0.map { String(format: "%02x", $0) }.joined() } }
let pe = PropertyListEncoder(); pe.outputFormat = .binary
let none: Data? = nil
let failed: Data? = try? pe.encode(Double.nan as Double? == nil ? [1] : [Int]())
print("layout none", bits(none), "empty", bits(Data() as Data?), "size", MemoryLayout<Data?>.size)
print("is none nil:", none == nil, "try-encode empty array bytes:", failed?.count ?? -1)
let r = Rec(ids: [], a: try? pe.encode([1, 2]), b: none, c: nil)
let out = try! pe.encode(r)
let top = try! PropertyListSerialization.propertyList(from: out, format: nil) as! [String: Any]
print("plist keys:", top.keys.sorted(), "b:", (top["b"] as? Data).map { "data \($0.count)" } ?? "absent")
do { let back = try PropertyListDecoder().decode(Rec.self, from: out); print("plist round trip ok, b nil:", back.b == nil, "a:", hex(back.a ?? Data())) }
catch { print("plist round trip FAILED:", error) }
let js = try! JSONEncoder().encode(r); print("json:", String(data: js, encoding: .utf8)!)
do { let back = try JSONDecoder().decode(Rec.self, from: js); print("json round trip ok, c nil:", back.c == nil) } catch { print("json round trip FAILED:", error) }
// Directions: a nil made by the system and read here, and a nil made here and read by the system.
print("system nil read here (file contents):", FileManager.default.contents(atPath: "/nonexistent-a2x") == nil)
print("system nil read here (defaults data):", UserDefaults.standard.data(forKey: "a2x.none.such") == nil)
var rq = URLRequest(url: URL(string: "http://localhost/")!); rq.httpBody = none
print("our nil read by the system (request body):", rq.httpBody == nil)
@inline(never) func gen<T>(_ v: T?) -> Bool { var d = [String: T](); d["k"] = v; return d["k"] == nil && d.isEmpty }
print("our nil through generic dictionary:", gen(none))
let anyv: Any = none as Any; print("our nil as Any described:", String(describing: anyv))
