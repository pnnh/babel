import Cocoa

/// 原生 AppKit 非激活毛玻璃候选词浮窗（跟随输入光标展示）
@MainActor
public final class CandidatePanel {
    public static let shared = CandidatePanel()

    private let panel: NSPanel
    private let effectView: NSVisualEffectView
    private let stackView: NSStackView

    private init() {
        panel = NSPanel(
            contentRect: NSRect(x: 0, y: 0, width: 120, height: 34),
            styleMask: [.borderless, .nonactivatingPanel],
            backing: .buffered,
            defer: false
        )
        panel.level = NSWindow.Level(rawValue: Int(CGShieldingWindowLevel()) + 1)
        panel.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
        panel.isOpaque = false
        panel.backgroundColor = .clear
        panel.hasShadow = true
        panel.hidesOnDeactivate = false
        panel.isFloatingPanel = true

        effectView = NSVisualEffectView(frame: .zero)
        effectView.material = .popover
        effectView.blendingMode = .behindWindow
        effectView.state = .active
        effectView.wantsLayer = true
        effectView.layer?.cornerRadius = 9
        effectView.layer?.masksToBounds = true
        effectView.translatesAutoresizingMaskIntoConstraints = false

        stackView = NSStackView(frame: .zero)
        stackView.orientation = .horizontal
        stackView.alignment = .centerY
        stackView.spacing = 6
        stackView.edgeInsets = NSEdgeInsets(top: 6, left: 10, bottom: 6, right: 10)
        stackView.translatesAutoresizingMaskIntoConstraints = false

        effectView.addSubview(stackView)
        NSLayoutConstraint.activate([
            stackView.leadingAnchor.constraint(equalTo: effectView.leadingAnchor),
            stackView.trailingAnchor.constraint(equalTo: effectView.trailingAnchor),
            stackView.topAnchor.constraint(equalTo: effectView.topAnchor),
            stackView.bottomAnchor.constraint(equalTo: effectView.bottomAnchor),
        ])

        panel.contentView = effectView
    }

    /// 刷新候选列表与页码并将浮窗锚定到光标屏幕坐标
    public func update(candidates: [String], pageIndex: Int, totalPages: Int, cursorRect: NSRect) {
        guard !candidates.isEmpty else {
            hide()
            return
        }

        for arranged in stackView.arrangedSubviews {
            stackView.removeArrangedSubview(arranged)
            arranged.removeFromSuperview()
        }

        for (index, word) in candidates.enumerated() {
            let itemView = makeCandidateItemView(index: index + 1, word: word, isHighlighted: index == 0)
            stackView.addArrangedSubview(itemView)
        }

        if totalPages > 1 {
            let pageLabel = NSTextField(labelWithString: "\(pageIndex + 1)/\(totalPages)  - =")
            pageLabel.font = NSFont.monospacedDigitSystemFont(ofSize: 11, weight: .regular)
            pageLabel.textColor = NSColor.secondaryLabelColor
            stackView.addArrangedSubview(pageLabel)
        }

        stackView.layoutSubtreeIfNeeded()
        effectView.layoutSubtreeIfNeeded()
        let rawSize = effectView.fittingSize
        let panelSize = NSSize(width: ceil(max(rawSize.width, 60)), height: ceil(max(rawSize.height, 28)))

        let anchorRect: NSRect
        if cursorRect == .zero || (cursorRect.origin == .zero && cursorRect.size == .zero) {
            let mouse = NSEvent.mouseLocation
            anchorRect = NSRect(x: mouse.x, y: mouse.y, width: 1, height: 18)
        } else {
            anchorRect = cursorRect
        }

        let targetOrigin = computeOrigin(for: panelSize, anchorRect: anchorRect)
        panel.setFrame(NSRect(origin: targetOrigin, size: panelSize), display: true)
        panel.orderFrontRegardless()

        BabelLogger.ui.debug(
            "CandidatePanel updated: count=\(candidates.count) page=\(pageIndex + 1)/\(totalPages) origin=(\(targetOrigin.x),\(targetOrigin.y))"
        )
    }

    /// 立即隐藏候选浮窗
    public func hide() {
        guard panel.isVisible else { return }
        panel.orderOut(nil)
        BabelLogger.ui.debug("CandidatePanel hidden")
    }

    private func makeCandidateItemView(index: Int, word: String, isHighlighted: Bool) -> NSView {
        let container = NSView(frame: .zero)
        container.translatesAutoresizingMaskIntoConstraints = false
        container.wantsLayer = true
        if isHighlighted {
            container.layer?.backgroundColor = NSColor.controlAccentColor.withAlphaComponent(0.18).cgColor
            container.layer?.cornerRadius = 5
        }

        let attributed = NSMutableAttributedString(
            string: "\(index). ",
            attributes: [
                .font: NSFont.monospacedDigitSystemFont(ofSize: 12, weight: isHighlighted ? .bold : .medium),
                .foregroundColor: isHighlighted ? NSColor.controlAccentColor : NSColor.secondaryLabelColor,
            ]
        )
        attributed.append(
            NSAttributedString(
                string: word,
                attributes: [
                    .font: NSFont.systemFont(ofSize: 15, weight: isHighlighted ? .semibold : .regular),
                    .foregroundColor: NSColor.labelColor,
                ]
            )
        )

        let label = NSTextField(labelWithAttributedString: attributed)
        label.translatesAutoresizingMaskIntoConstraints = false
        label.lineBreakMode = .byTruncatingTail
        label.setContentCompressionResistancePriority(.required, for: .horizontal)

        container.addSubview(label)
        NSLayoutConstraint.activate([
            label.leadingAnchor.constraint(equalTo: container.leadingAnchor, constant: 5),
            label.trailingAnchor.constraint(equalTo: container.trailingAnchor, constant: -5),
            label.topAnchor.constraint(equalTo: container.topAnchor, constant: 2),
            label.bottomAnchor.constraint(equalTo: container.bottomAnchor, constant: -2),
        ])
        return container
    }

    private func computeOrigin(for panelSize: NSSize, anchorRect: NSRect) -> NSPoint {
        let margin: CGFloat = 6
        var originX = anchorRect.minX
        var originY = anchorRect.minY - panelSize.height - margin

        let screen = NSScreen.screens.first { $0.frame.contains(anchorRect.origin) } ?? NSScreen.main
        if let visibleFrame = screen?.visibleFrame {
            // 底部空间不足时自动翻转到光标上方
            if originY < visibleFrame.minY {
                originY = anchorRect.maxY + margin
            }
            if originY + panelSize.height > visibleFrame.maxY {
                originY = visibleFrame.maxY - panelSize.height - 8
            }
            if originX + panelSize.width > visibleFrame.maxX {
                originX = visibleFrame.maxX - panelSize.width - 8
            }
            if originX < visibleFrame.minX {
                originX = visibleFrame.minX + 8
            }
        }
        return NSPoint(x: originX, y: originY)
    }
}

