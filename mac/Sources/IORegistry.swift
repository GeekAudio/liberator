import Foundation
import IOKit

func prop(_ e: io_registry_entry_t, _ k: String) -> Any? {
    IORegistryEntryCreateCFProperty(e, k as CFString, kCFAllocatorDefault, 0)?.takeRetainedValue()
}
func u32(_ e: io_registry_entry_t, _ k: String) -> UInt32? {
    HardwareMap.integer(prop(e, k), maximum: UInt64(UInt32.max)).map { UInt32($0) }
}
func str(_ e: io_registry_entry_t, _ k: String) -> String? {
    if let s = prop(e, k) as? String { return s }
    if let d = prop(e, k) as? Data { return String(decoding: d.prefix { $0 != 0 }, as: UTF8.self) }
    return nil
}
func regName(_ e: io_registry_entry_t) -> String {
    var n = [CChar](repeating: 0, count: 128); IORegistryEntryGetName(e, &n); return String(cString: n)
}
func className(_ e: io_registry_entry_t) -> String {
    var n = [CChar](repeating: 0, count: 128); IOObjectGetClass(e, &n); return String(cString: n)
}
func children(_ e: io_registry_entry_t) -> [io_registry_entry_t] {
    var it: io_iterator_t = 0, out: [io_registry_entry_t] = []
    guard IORegistryEntryGetChildIterator(e, kIOServicePlane, &it) == KERN_SUCCESS else { return out }
    var c = IOIteratorNext(it); while c != 0 { out.append(c); c = IOIteratorNext(it) }
    IOObjectRelease(it); return out
}
func services(_ cls: String) -> [io_registry_entry_t] {
    var it: io_iterator_t = 0, out: [io_registry_entry_t] = []
    guard IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching(cls), &it) == KERN_SUCCESS else { return out }
    var s = IOIteratorNext(it); while s != 0 { out.append(s); s = IOIteratorNext(it) }
    IOObjectRelease(it); return out
}

func pciDisplays() -> [[String: Any]] {
    services("IOPCIDevice").compactMap { s in
        defer { IOObjectRelease(s) }
        guard let cls = u32(s, "class-code"), cls >> 16 == 0x03, let v = u32(s, "vendor-id"), let d = u32(s, "device-id") else { return nil }
        var path = [CChar](repeating: 0, count: 512)
        let located = IORegistryEntryGetPath(s, kIOServicePlane, &path) == KERN_SUCCESS
        var identity = Profile.displayIdentity(vendor: v, device: d,
                                               subsystemVendor: u32(s, "subsystem-vendor-id"),
                                               subsystemDevice: u32(s, "subsystem-id"),
                                               path: located ? String(cString: path) : "")
        identity["model"] = str(s, "model") ?? ""
        // the facts the NVIDIA kext publishes on the card (BAR window, Resizable BAR, Above 4G, link power); absent when it is not running
        var facts: [String: Any] = [:]
        for k in ["nvrm-bar1-mb", "nvrm-bar1-firmware-mb", "nvrm-rebar-max-mb"] { if let v = u32(s, k) { facts[k] = Int(v) } }
        for k in ["nvrm-rebar", "nvrm-above-4g", "nvrm-aspm"] { if let v = str(s, k) { facts[k] = v } }
        if !facts.isEmpty { identity["nvrm"] = facts }
        return identity
    }
}

/// Vendor and device ids of every PCI function, for the checks that look for one adapter.
func pciIds() -> [(vendor: UInt32, device: UInt32)] {
    services("IOPCIDevice").compactMap { s in
        defer { IOObjectRelease(s) }
        guard let v = u32(s, "vendor-id"), let d = u32(s, "device-id") else { return nil }
        return (v & 0xffff, d & 0xffff)
    }
}

func usbControllers() -> [[String: Any]] {
    var out: [[String: Any]] = []
    for x in services("AppleUSBXHCI") {
        var parent: io_registry_entry_t = 0
        IORegistryEntryGetParentEntry(x, kIOServicePlane, &parent)
        let ven = u32(parent, "vendor-id").map { $0 & 0xffff } ?? 0, dev = u32(parent, "device-id").map { $0 & 0xffff } ?? 0
        var path = [CChar](repeating: 0, count: 512)
        IORegistryEntryGetPath(parent, kIOServicePlane, &path)
        var ports: [[String: Any]] = []
        for p in children(x) {
            let cls = className(p)
            if cls.hasPrefix("AppleUSB"), cls.hasSuffix("XHCIPort") {
                let devs = children(p).filter { className($0).contains("USB") && className($0).contains("Device") || className($0) == "IOUSBHostDevice" }
                let names = devs.map { str($0, "USB Product Name") ?? str($0, "kUSBProductString") ?? regName($0) }
                ports.append(["name": regName(p), "port": Int(u32(p, "port") ?? 0), "usb3": cls.contains("30"),
                              "connector": Int(u32(p, "UsbConnector") ?? 255), "connectorKnown": u32(p, "UsbConnector") != nil, "devices": names,
                              "comment": str(p, "#comment") ?? ""])
                devs.forEach { IOObjectRelease($0) }
            }
            IOObjectRelease(p)
        }
        out.append(["controller": regName(parent), "key": String(cString: path), "vendor": String(format: "%04X", ven), "device": String(format: "%04X", dev),
                    "path": String(cString: path), "ports": ports.sorted { ($0["port"] as! Int) < ($1["port"] as! Int) }])
        IOObjectRelease(parent); IOObjectRelease(x)
    }
    return out
}

func usbControllerKey(_ c: [String: Any]) -> String {
    let key = c["key"] as? String ?? ""
    return key.isEmpty ? (c["controller"] as? String ?? "") : key
}

func utbMap(_ ctrls: [[String: Any]], _ sel: [String: [String: Int]]) -> ([String: Any]?, String?) {
    var pers: [String: Any] = [:]
    let keys = Set(ctrls.map(usbControllerKey))
    if sel.contains(where: { !keys.contains($0.key) && !$0.value.isEmpty }) { return (nil, "A selected USB controller is no longer present. Scan again.") }
    var matches = Set<String>()
    for c in ctrls {
        let name = c["controller"] as! String
        let key = usbControllerKey(c)
        guard let chosen = sel[key], !chosen.isEmpty else { continue }
        if chosen.count > 15 { return (nil, "\(name) has \(chosen.count) ports picked; macOS allows 15 per controller. Untick some.") }
        let id = "0x\(c["device"]!)\(c["vendor"]!)"
        let path = c["path"] as? String ?? ""
        let sameId = ctrls.filter { "0x\($0["device"]!)\($0["vendor"]!)" == id }.count
        if sameId > 1 && path.isEmpty { return (nil, "USB controllers share the PCI id \(id), but their registry paths are unavailable. Scan again.") }
        let match = path.isEmpty ? id : path
        if !matches.insert(match).inserted { return (nil, "Two selected USB controllers have the same identity. Scan again.") }
        var ports: [String: Any] = [:]
        var highest: UInt32 = 0
        var numbers = Set<UInt32>()
        for p in c["ports"] as! [[String: Any]] {
            let pn = p["name"] as! String
            guard let conn = chosen[pn] else { continue }
            guard let number = p["port"] as? Int, number > 0, let value = UInt32(exactly: number), numbers.insert(value).inserted,
                  [0, 3, 9, 10, 255].contains(conn) else { return (nil, "\(name) has an invalid port or connector selection. Scan again.") }
            highest = max(highest, value)
            var n = value.littleEndian
            ports[pn] = ["port": Data(bytes: &n, count: 4), "UsbConnector": conn,
                         "#comment": ((p["devices"] as? [String]) ?? []).joined(separator: ", ")]
        }
        if ports.count != chosen.count { return (nil, "Some selected ports on \(name) are no longer present. Scan again.") }
        var top = highest.littleEndian
        var personality: [String: Any] = ["CFBundleIdentifier": "com.dhinakg.USBToolBox.kext", "IOClass": "USBToolBox", "IOMatchCategory": "USBToolBox",
                      "IOPCIPrimaryMatch": id, "IOProviderClass": "IOPCIDevice",
                      "IOProviderMergeProperties": ["ports": ports, "port-count": Data(bytes: &top, count: 4)]]
        if !path.isEmpty { personality["IOPathMatch"] = path }
        pers["Controller-\(pers.count)"] = personality
    }
    if pers.isEmpty { return (nil, "No ports picked.") }
    return (["CFBundleDevelopmentRegion": "English", "CFBundleIdentifier": "com.nullmoth.UTBMap", "CFBundleInfoDictionaryVersion": "6.0",
             "CFBundleName": "UTBMap", "CFBundlePackageType": "KEXT", "CFBundleShortVersionString": "1.0", "CFBundleSignature": "????",
             "CFBundleVersion": "1.0", "IOKitPersonalities": pers, "OSBundleLibraries": ["com.dhinakg.USBToolBox.kext": "1.0.0"],
             "OSBundleRequired": "Root"], nil)
}
