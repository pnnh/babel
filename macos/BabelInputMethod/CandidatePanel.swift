import Cocoa

/// 原生 AppKit 非激活双层毛玻璃候选面板（上层：英文主输出预览与简短中文核对句；下层：当前词 1–9 手动纠偏）
@MainActor
public final class CandidatePanel {
    public static let shared = CandidatePanel()

    private let panel: NSPanel
    private let effectView: NSVisualEffectView
    private let rootStackView: NSStackView
    private let previewStackView: NSStackView
    private let previewLabel: NSTextField
    private let tipLabel: NSTextField
    private let separatorBox: NSBox
    private let candidateStackView: NSStackView

    private init() {
        panel = NSPanel(
            contentRect: NSRect(x: 0, y: 0, width: 160, height: 34),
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

        rootStackView = NSStackView(frame: .zero)
        rootStackView.orientation = .vertical
        rootStackView.alignment = .leading
        rootStackView.spacing = 5
        rootStackView.edgeInsets = NSEdgeInsets(top: 7, left: 10, bottom: 7, right: 10)
        rootStackView.translatesAutoresizingMaskIntoConstraints = false

        previewStackView = NSStackView(frame: .zero)
        previewStackView.orientation = .vertical
        previewStackView.alignment = .leading
        previewStackView.spacing = 2
        previewStackView.translatesAutoresizingMaskIntoConstraints = false

        previewLabel = NSTextField(wrappingLabelWithString: "")
        previewLabel.translatesAutoresizingMaskIntoConstraints = false
        previewLabel.maximumNumberOfLines = 2
        previewLabel.preferredMaxLayoutWidth = 460
        previewLabel.lineBreakMode = .byWordWrapping

        tipLabel = NSTextField(wrappingLabelWithString: "")
        tipLabel.translatesAutoresizingMaskIntoConstraints = false
        tipLabel.maximumNumberOfLines = 2
        tipLabel.preferredMaxLayoutWidth = 460
        tipLabel.font = NSFont.systemFont(ofSize: 11.5, weight: .regular)
        tipLabel.textColor = NSColor.secondaryLabelColor

        previewStackView.addArrangedSubview(previewLabel)
        previewStackView.addArrangedSubview(tipLabel)

        separatorBox = NSBox(frame: .zero)
        separatorBox.boxType = .separator
        separatorBox.translatesAutoresizingMaskIntoConstraints = false

        candidateStackView = NSStackView(frame: .zero)
        candidateStackView.orientation = .horizontal
        candidateStackView.alignment = .centerY
        candidateStackView.spacing = 6
        candidateStackView.translatesAutoresizingMaskIntoConstraints = false

        rootStackView.addArrangedSubview(previewStackView)
        rootStackView.addArrangedSubview(separatorBox)
        rootStackView.addArrangedSubview(candidateStackView)

        effectView.addSubview(rootStackView)
        NSLayoutConstraint.activate([
            rootStackView.leadingAnchor.constraint(equalTo: effectView.leadingAnchor),
            rootStackView.trailingAnchor.constraint(equalTo: effectView.trailingAnchor),
            rootStackView.topAnchor.constraint(equalTo: effectView.topAnchor),
            rootStackView.bottomAnchor.constraint(equalTo: effectView.bottomAnchor),
            separatorBox.widthAnchor.constraint(equalTo: rootStackView.widthAnchor, constant: -20),
        ])

        panel.contentView = effectView
    }

    /// 刷新双层面板（上层整句预览+学习提示，下层当前词 1–9 候选或零命中中性提醒）并将浮窗锚定到光标屏幕坐标
    public func update(
        previewText: String,
        previewState: String,
        learningTip: String,
        candidates: [String],
        candidateHint: String = "",
        pageIndex: Int,
        totalPages: Int,
        cursorRect: NSRect
    ) {
        let hasPreview = !previewText.isEmpty
        let hasCandidates = !candidates.isEmpty
        let hasHint = !hasCandidates && !candidateHint.isEmpty
        guard hasPreview || hasCandidates || hasHint else {
            hide()
            return
        }

        if hasPreview {
            let attributed = NSMutableAttributedString(
                string: previewText,
                attributes: [
                    .font: NSFont.systemFont(ofSize: 14, weight: .medium),
                    .foregroundColor: NSColor.labelColor,
                ]
            )
            if previewState == "Debouncing" || previewState == "Generating" {
                attributed.append(
                    NSAttributedString(
                        string: " · AI 译写中…",
                        attributes: [
                            .font: NSFont.systemFont(ofSize: 11.5, weight: .regular),
                            .foregroundColor: NSColor.secondaryLabelColor,
                        ]
                    )
                )
            } else if previewState == "Ready" {
                attributed.append(
                    NSAttributedString(
                        string: " · AI",
                        attributes: [
                            .font: NSFont.systemFont(ofSize: 11, weight: .semibold),
                            .foregroundColor: NSColor.controlAccentColor,
                        ]
                    )
                )
            }
            previewLabel.attributedStringValue = attributed

            if learningTip.isEmpty {
                tipLabel.stringValue = ""
                tipLabel.isHidden = true
            } else {
                tipLabel.stringValue = "中文：\(learningTip)"
                tipLabel.isHidden = false
            }
            previewStackView.isHidden = false
        } else {
            previewLabel.stringValue = ""
            tipLabel.stringValue = ""
            tipLabel.isHidden = true
            previewStackView.isHidden = true
        }

        for arranged in candidateStackView.arrangedSubviews {
            candidateStackView.removeArrangedSubview(arranged)
            arranged.removeFromSuperview()
        }

        if hasCandidates {
            if pageIndex > 0 {
                candidateStackView.addArrangedSubview(makePageArrowView(symbol: "◀"))
            }
            for (index, word) in candidates.enumerated() {
                let itemView = makeCandidateItemView(index: index + 1, word: word, isHighlighted: index == 0)
                candidateStackView.addArrangedSubview(itemView)
            }
            if totalPages > 1 && pageIndex + 1 < totalPages {
                candidateStackView.addArrangedSubview(makePageArrowView(symbol: "▶"))
            }

            if totalPages > 1 {
                let pageLabel = NSTextField(labelWithString: "\(pageIndex + 1)/\(totalPages)  - =")
                pageLabel.font = NSFont.monospacedDigitSystemFont(ofSize: 11, weight: .regular)
                pageLabel.textColor = NSColor.secondaryLabelColor
                candidateStackView.addArrangedSubview(pageLabel)
            }
            candidateStackView.isHidden = false
        } else if hasHint {
            let hintLabel = NSTextField(labelWithString: candidateHint)
            hintLabel.font = NSFont.systemFont(ofSize: 12, weight: .regular)
            hintLabel.textColor = NSColor.secondaryLabelColor
            hintLabel.setContentCompressionResistancePriority(.required, for: .horizontal)
            candidateStackView.addArrangedSubview(hintLabel)
            candidateStackView.isHidden = false
        } else {
            candidateStackView.isHidden = true
        }

        separatorBox.isHidden = !(hasPreview && (hasCandidates || hasHint))

        rootStackView.layoutSubtreeIfNeeded()
        effectView.layoutSubtreeIfNeeded()
        let rawSize = effectView.fittingSize
        let panelSize = NSSize(width: ceil(max(rawSize.width, 80)), height: ceil(max(rawSize.height, 30)))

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
            "CandidatePanel updated: previewLen=\(previewText.count) state=\(previewState) cands=\(candidates.count) page=\(pageIndex + 1)/\(totalPages)"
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

    private func makePageArrowView(symbol: String) -> NSView {
        let label = NSTextField(labelWithString: symbol)
        label.font = NSFont.systemFont(ofSize: 11, weight: .semibold)
        label.textColor = NSColor.controlAccentColor
        label.setContentCompressionResistancePriority(.required, for: .horizontal)
        return label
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

