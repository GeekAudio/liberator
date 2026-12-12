import Foundation

// A Swift class realized in place receives the native NSInvocation directly.
@objc(MenuGeometryProbe)
final class MenuGeometryProbe: NSObject {
    @objc(popupWithMenu:direction:rect:dark:orientation:fromKeyboard:touchInitiated:accessibilityContainer:withReply:)
    dynamic func popup(_ menu: NSData, direction: Int, rect: FloatRect, dark: Bool,
                       orientation: Int, keyboard: Bool, touch: Bool, container: NSData,
                       reply: @escaping (NSData) -> Void) {
        recordMenuRect(rect, direction, dark ? 1 : 0, orientation,
                       keyboard ? 1 : 0, touch ? 1 : 0,
                       Unmanaged.passUnretained(menu).toOpaque(),
                       Unmanaged.passUnretained(container).toOpaque())
        reply(menu)
    }
}

@_cdecl("makeMenuProbe")
public func makeMenuProbe() -> UnsafeMutableRawPointer {
    Unmanaged.passRetained(MenuGeometryProbe()).toOpaque()
}
