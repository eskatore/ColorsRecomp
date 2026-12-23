import AppKit
// macicon.swift IN.png OUT.png: artwork on Apple's icon grid (824 of 1024 points, rounded, soft shadow)
let a = CommandLine.arguments
let source = NSImage(contentsOfFile: a[1])!.cgImage(forProposedRect: nil, context: nil, hints: nil)!
let context = CGContext(data: nil, width: 1024, height: 1024, bitsPerComponent: 8, bytesPerRow: 0,
                        space: CGColorSpace(name: CGColorSpace.sRGB)!,
                        bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
context.interpolationQuality = .high
let box = CGRect(x: 100, y: 100, width: 824, height: 824)
let shape = CGPath(roundedRect: box, cornerWidth: 185, cornerHeight: 185, transform: nil)
context.setShadow(offset: CGSize(width: 0, height: -10), blur: 20, color: CGColor(gray: 0, alpha: 0.35))
context.addPath(shape); context.setFillColor(CGColor(gray: 0, alpha: 1)); context.fillPath()
context.setShadow(offset: .zero, blur: 0, color: nil)
context.addPath(shape); context.clip(); context.draw(source, in: box)
let output = NSBitmapImageRep(cgImage: context.makeImage()!).representation(using: .png, properties: [:])!
try! output.write(to: URL(fileURLWithPath: a[2]))
