// vsync-counter: draws a frame counter full screen on the Ripsaw display and logs, for each
// counter value, the host time Apple reports the frame as displayed (MTLDrawable.presentedTime).
// Paired with `ripsawctl lagtrace`, which logs when the same counter's frame arrives over USB.
// The counter uses the latency-clock layout that rs_latency_decode reads (two rows of 40 cells
// at 40-50 % and 55-65 % of the height: cell 0 white, cell 1 black, cells 2..33 = bits 31..0).
//
// Build: swiftc -O -o ~/Code/ripsaw-build/vsync-counter tools/latency/vsync-counter.swift
// Run:   ~/Code/ripsaw-build/vsync-counter SECONDS OUT.csv [screen-name-part]
import AppKit
import Metal
import QuartzCore

let args = CommandLine.arguments
guard args.count >= 3, let seconds = Double(args[1]) else {
    FileHandle.standardError.write("usage: vsync-counter SECONDS OUT.csv [screen-name-part]\n".data(using: .utf8)!)
    exit(2)
}
let outPath = args[2]
let screenPart = args.count > 3 ? args[3] : "Ripsaw"

final class Counter: NSObject, NSApplicationDelegate {
    let seconds: Double, outPath: String, screenPart: String
    init(seconds: Double, outPath: String, screenPart: String) {
        self.seconds = seconds; self.outPath = outPath; self.screenPart = screenPart
    }
    var window: NSWindow!
    var layer: CAMetalLayer!
    let device = MTLCreateSystemDefaultDevice()!
    lazy var queue = device.makeCommandQueue()!
    var counter: UInt32 = 1
    var link: CADisplayLink?
    var rows: [UInt32: Double] = [:]
    let lock = NSLock()
    var width = 0, height = 0
    var pattern: MTLBuffer?
    var start = CACurrentMediaTime()

    func applicationDidFinishLaunching(_ n: Notification) {
        guard let screen = NSScreen.screens.first(where: { $0.localizedName.contains(screenPart) }) else {
            print("no screen named like \"\(screenPart)\"; screens: \(NSScreen.screens.map { $0.localizedName })")
            exit(1)
        }
        print("screen: \(screen.localizedName), \(screen.frame.size), scale \(screen.backingScaleFactor)")
        window = NSWindow(contentRect: screen.frame, styleMask: [.borderless], backing: .buffered, defer: false, screen: screen)
        window.level = .screenSaver
        window.setFrame(screen.frame, display: true)
        let v = NSView(frame: NSRect(origin: .zero, size: screen.frame.size))
        layer = CAMetalLayer()
        layer.device = device
        layer.pixelFormat = .bgra8Unorm
        layer.framebufferOnly = false
        layer.displaySyncEnabled = true
        layer.maximumDrawableCount = 3
        layer.contentsScale = screen.backingScaleFactor
        width = Int(screen.frame.width * screen.backingScaleFactor)
        height = Int(screen.frame.height * screen.backingScaleFactor)
        layer.drawableSize = CGSize(width: width, height: height)
        v.wantsLayer = true
        v.layer = layer
        window.contentView = v
        window.makeKeyAndOrderFront(nil)
        NSCursor.hide()
        pattern = device.makeBuffer(length: width * height * 4, options: .storageModeShared)
        memset(pattern!.contents(), 0, width * height * 4)
        link = v.displayLink(target: self, selector: #selector(tick))
        link?.add(to: .main, forMode: .common)
        start = CACurrentMediaTime()
    }

    func paint(_ value: UInt32) {
        let p = pattern!.contents().assumingMemoryBound(to: UInt32.self)
        let cw = Double(width) / 40.0
        for (f0, f1) in [(0.40, 0.50), (0.55, 0.65)] {
            let y0 = Int((Double(height) * f0).rounded()), y1 = Int((Double(height) * f1).rounded())
            var line = [UInt32](repeating: 0xFF000000, count: width)
            for i in 0..<40 {
                var white = false
                if i == 0 { white = true } else if i >= 2 && i <= 33 { white = (value >> UInt32(33 - i)) & 1 == 1 }
                let x0 = Int((Double(i) * cw).rounded(.down)), x1 = min(width, Int((Double(i + 1) * cw).rounded(.up)))
                for x in x0..<x1 { line[x] = white ? 0xFFFFFFFF : 0xFF000000 }
            }
            for y in y0..<y1 { line.withUnsafeBufferPointer { _ = memcpy(p + y * width, $0.baseAddress!, width * 4) } }
        }
    }

    @objc func tick(_ l: CADisplayLink) {
        if CACurrentMediaTime() - start > seconds { finish() }
        guard let d = layer.nextDrawable(), let cb = queue.makeCommandBuffer(), let blit = cb.makeBlitCommandEncoder() else { return }
        let value = counter
        counter &+= 1
        paint(value)
        blit.copy(from: pattern!, sourceOffset: 0, sourceBytesPerRow: width * 4, sourceBytesPerImage: width * height * 4,
                  sourceSize: MTLSize(width: width, height: height, depth: 1), to: d.texture, destinationSlice: 0,
                  destinationLevel: 0, destinationOrigin: MTLOrigin(x: 0, y: 0, z: 0))
        blit.endEncoding()
        d.addPresentedHandler { [weak self] dr in
            guard let self, dr.presentedTime > 0 else { return }
            self.lock.lock(); self.rows[value] = dr.presentedTime; self.lock.unlock()
        }
        cb.present(d)
        cb.commit()
        cb.waitUntilScheduled()
    }

    func finish() {
        link?.invalidate()
        lock.lock()
        var out = "counter,presented_ns\n"
        for (k, t) in rows.sorted(by: { $0.key < $1.key }) { out += "\(k),\(Int64(t * 1e9))\n" }
        let n = rows.count
        lock.unlock()
        try? out.write(toFile: outPath, atomically: true, encoding: .utf8)
        print("frames drawn \(counter - 1), with a presented time \(n), written to \(outPath)")
        exit(0)
    }
}

let app = NSApplication.shared
app.setActivationPolicy(.regular)
let delegate = Counter(seconds: seconds, outPath: outPath, screenPart: screenPart)
app.delegate = delegate
app.activate(ignoringOtherApps: true)
app.run()
