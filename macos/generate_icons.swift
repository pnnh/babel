import Cocoa
import CoreGraphics
import CoreText
import Foundation

/// 构建圆角矩形路径
func makeRoundedRectPath(rect: CGRect, cornerRadius: CGFloat) -> CGPath {
    return CGPath(roundedRect: rect, cornerWidth: cornerRadius, cornerHeight: cornerRadius, transform: nil)
}

/// 构建四角 AI 星芒路径（中心在 center，外半径 outerRadius，内腰半径 innerRadius）
func makeSparklePath(center: CGPoint, outerRadius: CGFloat, innerRadius: CGFloat) -> CGPath {
    let path = CGMutablePath()
    let pts: [CGPoint] = [
        CGPoint(x: center.x, y: center.y + outerRadius),
        CGPoint(x: center.x + innerRadius, y: center.y + innerRadius),
        CGPoint(x: center.x + outerRadius, y: center.y),
        CGPoint(x: center.x + innerRadius, y: center.y - innerRadius),
        CGPoint(x: center.x, y: center.y - outerRadius),
        CGPoint(x: center.x - innerRadius, y: center.y - innerRadius),
        CGPoint(x: center.x - outerRadius, y: center.y),
        CGPoint(x: center.x - innerRadius, y: center.y + innerRadius),
    ]
    path.move(to: pts[0])
    for i in 1..<pts.count {
        path.addLine(to: pts[i])
    }
    path.closeSubpath()
    return path
}

/// 构建居中缩放后的粗体 "B" 矢量路径
func makeLetterBPath(targetHeight: CGFloat, center: CGPoint) -> CGPath {
    let font = CTFontCreateWithName("Helvetica-Bold" as CFString, 100.0, nil)
    var char: UniChar = 66 // 'B'
    var glyph: CGGlyph = 0
    CTFontGetGlyphsForCharacters(font, &char, &glyph, 1)

    guard let rawPath = CTFontCreatePathForGlyph(font, glyph, nil) else {
        return CGMutablePath()
    }
    let bbox = rawPath.boundingBoxOfPath
    guard bbox.height > 0 else { return rawPath }

    let scale = targetHeight / bbox.height
    let scaledWidth = bbox.width * scale
    let scaledHeight = bbox.height * scale
    let tx = center.x - scaledWidth * 0.5 - bbox.minX * scale
    let ty = center.y - scaledHeight * 0.5 - bbox.minY * scale

    var transform = CGAffineTransform(translationX: tx, y: ty).scaledBy(x: scale, y: scale)
    return rawPath.copy(using: &transform) ?? rawPath
}

/// 生成状态栏与切换器专用 16x16 矢量镂空模板图标 (icon.pdf)
func generateMenuIconPDF(outputPath: String) throws {
    let size = CGSize(width: 16, height: 16)
    var mediaBox = CGRect(origin: .zero, size: size)
    let pdfData = NSMutableData()
    guard let consumer = CGDataConsumer(data: pdfData as CFMutableData),
          let ctx = CGContext(consumer: consumer, mediaBox: &mediaBox, nil)
    else {
        throw NSError(domain: "GenerateIcons", code: 1, userInfo: [NSLocalizedDescriptionKey: "无法创建 PDF CGContext"])
    }

    ctx.beginPage(mediaBox: &mediaBox)

    // 复合路径：圆角外框 + 内部字母 B + 右上角 AI 星芒，采用 evenOdd 规则真正镂空内部 Alpha
    let compound = CGMutablePath()
    let outerRect = CGRect(x: 1.0, y: 1.0, width: 14.0, height: 14.0)
    compound.addPath(makeRoundedRectPath(rect: outerRect, cornerRadius: 3.5))
    compound.addPath(makeLetterBPath(targetHeight: 7.8, center: CGPoint(x: 6.7, y: 7.6)))
    compound.addPath(makeSparklePath(center: CGPoint(x: 11.75, y: 11.75), outerRadius: 2.0, innerRadius: 0.55))

    ctx.setFillColor(CGColor(gray: 0.0, alpha: 1.0))
    ctx.addPath(compound)
    ctx.fillPath(using: .evenOdd)

    ctx.endPage()
    ctx.closePDF()

    let outURL = URL(fileURLWithPath: outputPath)
    try FileManager.default.createDirectory(at: outURL.deletingLastPathComponent(), withIntermediateDirectories: true)
    try pdfData.write(to: outURL, options: .atomic)
}

/// 按指定像素尺寸绘制高清 AppIcon 图像
func renderAppIconBitmap(pixelSize: Int) -> Data? {
    let s = CGFloat(pixelSize)
    guard let rep = NSBitmapImageRep(
        bitmapDataPlanes: nil,
        pixelsWide: pixelSize,
        pixelsHigh: pixelSize,
        bitsPerSample: 8,
        samplesPerPixel: 4,
        hasAlpha: true,
        isPlanar: false,
        colorSpaceName: .deviceRGB,
        bytesPerRow: 0,
        bitsPerPixel: 0
    ) else {
        return nil
    }
    rep.size = NSSize(width: s, height: s)

    NSGraphicsContext.saveGraphicsState()
    guard let nsCtx = NSGraphicsContext(bitmapImageRep: rep) else {
        NSGraphicsContext.restoreGraphicsState()
        return nil
    }
    NSGraphicsContext.current = nsCtx
    let ctx = nsCtx.cgContext

    ctx.clear(CGRect(x: 0, y: 0, width: s, height: s))
    ctx.setAllowsAntialiasing(true)
    ctx.setShouldAntialias(true)

    // macOS 标准圆角徽章外框（留出规范外边距）
    let margin = s * (100.0 / 1024.0)
    let boxSize = s - margin * 2.0
    let boxRect = CGRect(x: margin, y: margin, width: boxSize, height: boxSize)
    let cornerRadius = boxSize * 0.225
    let badgePath = makeRoundedRectPath(rect: boxRect, cornerRadius: cornerRadius)

    // 徽章外阴影
    ctx.saveGState()
    ctx.setShadow(
        offset: CGSize(width: 0, height: -s * 0.015),
        blur: s * 0.035,
        color: CGColor(red: 0.04, green: 0.06, blue: 0.18, alpha: 0.38)
    )
    ctx.addPath(badgePath)
    ctx.setFillColor(CGColor(red: 0.10, green: 0.12, blue: 0.34, alpha: 1.0))
    ctx.fillPath()
    ctx.restoreGState()

    // 渐变背景（深靛蓝 -> 科技蓝 -> 清亮青蓝）
    ctx.saveGState()
    ctx.addPath(badgePath)
    ctx.clip()

    let colorSpace = CGColorSpaceCreateDeviceRGB()
    let bgColors = [
        CGColor(red: 0.118, green: 0.106, blue: 0.294, alpha: 1.0), // #1E1B4B
        CGColor(red: 0.145, green: 0.388, blue: 0.922, alpha: 1.0), // #2563EB
        CGColor(red: 0.024, green: 0.714, blue: 0.831, alpha: 1.0), // #06B6D4
    ] as CFArray
    if let gradient = CGGradient(colorsSpace: colorSpace, colors: bgColors, locations: [0.0, 0.58, 1.0]) {
        ctx.drawLinearGradient(
            gradient,
            start: CGPoint(x: boxRect.minX, y: boxRect.minY),
            end: CGPoint(x: boxRect.maxX, y: boxRect.maxY),
            options: []
        )
    }

    // 微妙左上高光光晕
    let glowColors = [
        CGColor(red: 1.0, green: 1.0, blue: 1.0, alpha: 0.20),
        CGColor(red: 1.0, green: 1.0, blue: 1.0, alpha: 0.0),
    ] as CFArray
    if let glow = CGGradient(colorsSpace: colorSpace, colors: glowColors, locations: [0.0, 1.0]) {
        ctx.drawRadialGradient(
            glow,
            startCenter: CGPoint(x: boxRect.minX + boxSize * 0.28, y: boxRect.maxY - boxSize * 0.22),
            startRadius: 0,
            endCenter: CGPoint(x: boxRect.minX + boxSize * 0.28, y: boxRect.maxY - boxSize * 0.22),
            endRadius: boxSize * 0.75,
            options: []
        )
    }
    ctx.restoreGState()

    // 细腻内描边增强层次感
    ctx.saveGState()
    ctx.addPath(badgePath)
    ctx.setStrokeColor(CGColor(red: 1.0, green: 1.0, blue: 1.0, alpha: 0.24))
    ctx.setLineWidth(max(1.0, s * 0.012))
    ctx.strokePath()
    ctx.restoreGState()

    // 与 icon.pdf 严格保持等比例几何关系（14x14 -> boxSize）
    let ratio = boxSize / 14.0
    let letterCenter = CGPoint(
        x: boxRect.minX + (6.7 - 1.0) * ratio,
        y: boxRect.minY + (7.6 - 1.0) * ratio
    )
    let letterBPath = makeLetterBPath(targetHeight: 7.8 * ratio, center: letterCenter)

    let sparkleCenter = CGPoint(
        x: boxRect.minX + (11.75 - 1.0) * ratio,
        y: boxRect.minY + (11.75 - 1.0) * ratio
    )
    let sparklePath = makeSparklePath(
        center: sparkleCenter,
        outerRadius: 2.0 * ratio,
        innerRadius: 0.55 * ratio
    )

    // 前景柔和投影
    ctx.saveGState()
    ctx.setShadow(
        offset: CGSize(width: 0, height: -s * 0.012),
        blur: s * 0.025,
        color: CGColor(red: 0.03, green: 0.05, blue: 0.20, alpha: 0.35)
    )
    ctx.addPath(letterBPath)
    ctx.setFillColor(CGColor(red: 1.0, green: 1.0, blue: 1.0, alpha: 1.0))
    ctx.fillPath()
    ctx.restoreGState()

    // 右上角 AI 灵感星芒（暖白金渐变）
    ctx.saveGState()
    ctx.setShadow(
        offset: CGSize(width: 0, height: -s * 0.008),
        blur: s * 0.020,
        color: CGColor(red: 0.03, green: 0.05, blue: 0.20, alpha: 0.30)
    )
    ctx.addPath(sparklePath)
    ctx.clip()
    let starColors = [
        CGColor(red: 1.0, green: 0.98, blue: 0.80, alpha: 1.0), // #FFFAC2
        CGColor(red: 0.996, green: 0.788, blue: 0.212, alpha: 1.0), // #FEC936
    ] as CFArray
    if let starGradient = CGGradient(colorsSpace: colorSpace, colors: starColors, locations: [0.0, 1.0]) {
        ctx.drawLinearGradient(
            starGradient,
            start: CGPoint(x: sparkleCenter.x - 2.0 * ratio, y: sparkleCenter.y - 2.0 * ratio),
            end: CGPoint(x: sparkleCenter.x + 2.0 * ratio, y: sparkleCenter.y + 2.0 * ratio),
            options: []
        )
    }
    ctx.restoreGState()

    NSGraphicsContext.restoreGraphicsState()
    return rep.representation(using: .png, properties: [:])
}

/// 将多分辨率 PNG 直接打包为标准 Apple .icns 二进制容器（无需依赖外部 iconutil）
func generateAppIconICNS(outputPath: String) throws {
    let entries: [(String, Int)] = [
        ("icp4", 16),   // 16x16
        ("ic11", 32),   // 16x16@2x
        ("icp5", 32),   // 32x32
        ("ic12", 64),   // 32x32@2x
        ("ic07", 128),  // 128x128
        ("ic13", 256),  // 128x128@2x
        ("ic08", 256),  // 256x256
        ("ic14", 512),  // 256x256@2x
        ("ic09", 512),  // 512x512
        ("ic10", 1024), // 512x512@2x
    ]

    var body = Data()
    for (tag, size) in entries {
        guard let pngData = renderAppIconBitmap(pixelSize: size) else {
            throw NSError(domain: "GenerateIcons", code: 2, userInfo: [NSLocalizedDescriptionKey: "生成 PNG 失败: \(tag) (\(size)px)"])
        }
        guard let tagBytes = tag.data(using: .ascii), tagBytes.count == 4 else {
            throw NSError(domain: "GenerateIcons", code: 3, userInfo: [NSLocalizedDescriptionKey: "非法 ICNS Tag: \(tag)"])
        }
        var chunkLen = UInt32(8 + pngData.count).bigEndian
        body.append(tagBytes)
        body.append(Data(bytes: &chunkLen, count: 4))
        body.append(pngData)
    }

    var icnsData = Data("icns".utf8)
    var totalLen = UInt32(8 + body.count).bigEndian
    icnsData.append(Data(bytes: &totalLen, count: 4))
    icnsData.append(body)

    let outURL = URL(fileURLWithPath: outputPath)
    try FileManager.default.createDirectory(at: outURL.deletingLastPathComponent(), withIntermediateDirectories: true)
    try icnsData.write(to: outURL, options: .atomic)
}

let args = CommandLine.arguments
let resourcesDir = args.count > 1 ? args[1] : "macos/BabelInputMethod/Resources"

let pdfOut = "\(resourcesDir)/icon.pdf"
let icnsOut = "\(resourcesDir)/AppIcon.icns"

try generateMenuIconPDF(outputPath: pdfOut)
try generateAppIconICNS(outputPath: icnsOut)
print("Generated icons:\n  - \(pdfOut)\n  - \(icnsOut)")
