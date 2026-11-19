import CoreGraphics
var n: UInt32 = 0
CGGetOnlineDisplayList(0, nil, &n)
var ids = [CGDirectDisplayID](repeating: 0, count: Int(n))
CGGetOnlineDisplayList(n, &ids, &n)
for d in ids where CGDisplayIsBuiltin(d) == 0 {
    print("display \(d) vendor \(CGDisplayVendorNumber(d)) model \(CGDisplayModelNumber(d)) serial \(CGDisplaySerialNumber(d))")
    if let m = CGDisplayCopyDisplayMode(d) { print("current: \(m.pixelWidth)x\(m.pixelHeight) @ \(m.refreshRate) Hz") }
    let opts = [kCGDisplayShowDuplicateLowResolutionModes: true] as CFDictionary
    let all = (CGDisplayCopyAllDisplayModes(d, opts) as? [CGDisplayMode]) ?? []
    for m in all { print("  mode \(m.pixelWidth)x\(m.pixelHeight) @ \(m.refreshRate) Hz usable=\(m.isUsableForDesktopGUI())") }
}
