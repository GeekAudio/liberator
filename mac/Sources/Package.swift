// 1401
// Copyright (c) 2026 NullMoth Systems. SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

import Foundation

struct Package {
    static let version = "3.3"
    static let name = "nullmoth-nvidia-3.3.tar.gz"
    static let url = URL(string: "https://github.com/nullmoth/nvidia-macos-driver/releases/download/v3.3/nullmoth-nvidia-3.3.tar.gz")!
    static let sha256 = "f974ad6260532405b7e941e1f291ff84fe2d55914edfddaf60c825b6a3221bca"
}
// The AMD/Intel GPU and NPU driver (test): its own product and package, pinned like the NVIDIA driver's. An empty pin
// means no build of it is published yet.
struct GPUPackage {
    static let version = ""
    static let name = ""
    static let url: URL? = nil
    static let sha256 = ""
}
/// What one upload run produced: the site's ids, what each confirmed, the errors, and whether the queue could be
/// written at all (queued false: nothing was sent, errors has the reason).
struct UploadOutcome {
    var queued = true
    var ids: [String] = []
    var errors: [String] = []
    var acknowledgements: [[String: String]] = []
}
