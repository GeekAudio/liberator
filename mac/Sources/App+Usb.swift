// 1401
// Copyright (c) 2026 NullMoth Systems. SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

import Cocoa
import CryptoKit
import IOKit
import Metal
import WebKit
import UniformTypeIdentifiers

extension App {
    func usbWatch(_ on: Bool) {
        usbGeneration += 1
        usbTimer?.invalidate(); usbTimer = nil
        if on {
            seenUsb = [:]
            usbTimer = Timer.scheduledTimer(withTimeInterval: 1.0, repeats: true) { _ in self.usbTick() }
            usbTick()
        }
    }
    func usbTick() {
        let generation = usbGeneration
        DispatchQueue.global().async {
            let c = usbControllers()
            DispatchQueue.main.async {
                guard self.usbGeneration == generation else { return }
                for ctl in c {
                    let n = usbControllerKey(ctl)
                    for p in ctl["ports"] as! [[String: Any]] where !((p["devices"] as? [String]) ?? []).isEmpty {
                        self.seenUsb[n, default: []].insert(p["name"] as! String)
                    }
                }
                self.send("usb", ["controllers": c, "seen": self.seenUsb.mapValues { Array($0) }])
            }
        }
    }
    func usbWrite(_ sel: [String: [String: Int]], efi: String) {
        let (plist, err) = utbMap(usbControllers(), sel)
        guard let plist else { send("usbErr", err ?? "could not build the map"); return }
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent("nullmoth-utb-\(UUID().uuidString)/UTBMap.kext/Contents")
        SoftFail.value("create the USB map folder") { try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true) }
        guard let d = try? PropertyListSerialization.data(fromPropertyList: plist, format: .xml, options: 0),
              (try? d.write(to: dir.appendingPathComponent("Info.plist"))) != nil else { send("usbErr", "could not write the map"); return }
        // the script wants the folder that HOLDS UTBMap.kext (passing the .kext itself failed every map)
        run(mode: "usbmap", pkg: "", efi: efi, extra: ["--usbmap", dir.deletingLastPathComponent().deletingLastPathComponent().path])
    }
}
