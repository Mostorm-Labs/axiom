import AppKit

func fail(_ message: String) -> Never {
    FileHandle.standardError.write(Data((message + "\n").utf8))
    exit(EXIT_FAILURE)
}

guard CommandLine.arguments.count == 3 else {
    fail("Usage: swift stage_app_icon.swift <icon.svg> <Images.xcassets>")
}

let sourceURL = URL(fileURLWithPath: CommandLine.arguments[1])
let catalog = URL(fileURLWithPath: CommandLine.arguments[2], isDirectory: true)
var isDirectory: ObjCBool = false
guard catalog.pathExtension == "xcassets",
      FileManager.default.fileExists(atPath: catalog.path, isDirectory: &isDirectory),
      isDirectory.boolValue else {
    fail("Choose the Demo application's existing Xcode asset catalog.")
}

let side = 1024
let iconRect = CGRect(x: 0, y: 0, width: side, height: side)
var proposedRect = iconRect
guard let source = NSImage(contentsOf: sourceURL), source.size.width == source.size.height,
      let artwork = source.cgImage(forProposedRect: &proposedRect, context: nil, hints: nil),
      let colorSpace = CGColorSpace(name: CGColorSpace.sRGB),
      let context = CGContext(data: nil, width: side, height: side, bitsPerComponent: 8,
                              bytesPerRow: 0, space: colorSpace,
                              bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue) else {
    fail("Could not render the square Demo icon.")
}

// The iOS app icon needs an opaque background. Keep the artwork's original inset.
context.setFillColor(red: 243.0 / 255, green: 246.0 / 255, blue: 251.0 / 255, alpha: 1)
context.fill(iconRect)
context.interpolationQuality = .high
context.draw(artwork, in: iconRect)
guard let rendered = context.makeImage(),
      let png = NSBitmapImageRep(cgImage: rendered).representation(using: .png, properties: [:]) else {
    fail("Could not encode the iOS app icon as PNG.")
}

let appIcon = catalog.appendingPathComponent("AppIcon.appiconset", isDirectory: true)
let contents = """
{
  "images": [
    { "filename": "AppIcon.png", "idiom": "universal", "platform": "ios", "size": "1024x1024" }
  ],
  "info": { "author": "xcode", "version": 1 }
}
"""

do {
    try FileManager.default.createDirectory(at: appIcon, withIntermediateDirectories: true)
    try png.write(to: appIcon.appendingPathComponent("AppIcon.png"), options: .atomic)
    try Data((contents + "\n").utf8).write(to: appIcon.appendingPathComponent("Contents.json"), options: .atomic)
} catch {
    fail("Could not update the Demo app icon: \(error.localizedDescription)")
}
