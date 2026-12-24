// Make the iPad app's icon at build time (tools/build_ios.sh runs this).
//
// WHY AT BUILD TIME. The icon must be inside the app before it is signed, so the app cannot
// make it on first run the way it makes the other game-derived files. This repository holds
// no Capcom art, so the picture comes from the builder's own unpacked game: the box art, cut
// to the square around its logo. Without the game's files it is the project's own icon.
//
// Usage:  swift make_icon.swift <repo root> <out.xcassets>
import AppKit

let root = CommandLine.arguments[1], out = CommandLine.arguments[2]
func load(_ path: String) -> CGImage? {
    guard let data = NSData(contentsOfFile: path),
          let source = CGImageSourceCreateWithData(data, nil) else { return nil }
    return CGImageSourceCreateImageAtIndex(source, 0, nil)
}

let boxArt = load(root + "/assets/game/X_IMAGEID_GAME_BOXART.PNG")
// The art is 584x800 with the logo a little above the middle.
let logo = boxArt?.cropping(to: CGRect(x: 0, y: 125, width: 584, height: 584))
guard let picture = logo ?? load(root + "/tools/release/icon/cz_runtime.png") else {
    fatalError("neither the box art nor the project's icon could be read")
}

// No alpha channel: iPadOS rounds the corners itself and wants an opaque square.
let side = 1024, whole = CGRect(x: 0, y: 0, width: side, height: side)
let canvas = CGContext(data: nil, width: side, height: side, bitsPerComponent: 8, bytesPerRow: 0,
                       space: CGColorSpace(name: CGColorSpace.sRGB)!,
                       bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue)!
canvas.interpolationQuality = .high
canvas.setFillColor(.black)
canvas.fill(whole)
canvas.draw(picture, in: whole)

let set = URL(fileURLWithPath: out).appendingPathComponent("AppIcon.appiconset")
try FileManager.default.createDirectory(at: set, withIntermediateDirectories: true)
try NSBitmapImageRep(cgImage: canvas.makeImage()!).representation(using: .png, properties: [:])!
    .write(to: set.appendingPathComponent("icon.png"))
try """
{"images":[{"filename":"icon.png","idiom":"universal","platform":"ios","size":"1024x1024"}],
 "info":{"author":"xcode","version":1}}
""".write(to: set.appendingPathComponent("Contents.json"), atomically: true, encoding: .utf8)
print("icon: \(logo != nil ? "the game's box art" : "the project's own (no unpacked game)")")
