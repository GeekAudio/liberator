import Foundation

/// The one way 1401 saves a small choice or counter (the ARM decision, the report state, the tester switch, the early-updates
/// switch). False means nothing reached the disk, so the caller can say so or undo what depended on it, instead of the
/// failure vanishing.
enum StateFile {
    static func write(_ state: [String: Any], to file: URL) -> Bool {
        // JSONSerialization raises an Objective-C exception, not a Swift error, for a value it cannot hold
        guard JSONSerialization.isValidJSONObject(state) else { return false }
        do {
            try FileManager.default.createDirectory(at: file.deletingLastPathComponent(), withIntermediateDirectories: true)
            try JSONSerialization.data(withJSONObject: state, options: [.prettyPrinted, .sortedKeys]).write(to: file, options: .atomic)
            return true
        } catch { return false }
    }
}
