import Cocoa

/// 原生 AppKit 非激活 T 字毛玻璃浮窗（上栏：英文主输出+中文核对+🎓按钮；下栏：左列竖排 1–5 候选，右列按需教学提示）
@MainActor
public final class CandidatePanel {
    public static let shared = CandidatePanel()

    public var onTeachingCapClicked: (() -> Void)?

    private let panel: NSPanel
    private let effectView: NSVisualEffectView
    private let rootStackView: NSStackView
    private let previewStackView: NSStackView
    private let topHeaderRow: NSStackView
    private let previewLabel: NSTextField
    private let teachingCapButton: NSButton
    private let tipLabel: NSTextField
    private let separatorBox: NSBox
    private let bottomSplitStackView: NSStackView
    private let candidateStackView: NSStackView
    private let verticalSeparatorBox: NSBox
    private let teachingPanelStack: NSStackView
    private let teachingHeaderLabel: NSTextField
    private let teachingBodyLabel: NSTextField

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
        rootStackView.spacing = 6
        rootStackView.edgeInsets = NSEdgeInsets(top: 8, left: 10, bottom: 8, right: 10)
        rootStackView.translatesAutoresizingMaskIntoConstraints = false

        previewStackView = NSStackView(frame: .zero)
        previewStackView.orientation = .vertical
        previewStackView.alignment = .leading
        previewStackView.spacing = 2
        previewStackView.translatesAutoresizingMaskIntoConstraints = false

        topHeaderRow = NSStackView(frame: .zero)
        topHeaderRow.orientation = .horizontal
        topHeaderRow.alignment = .top
        topHeaderRow.spacing = 8
        topHeaderRow.translatesAutoresizingMaskIntoConstraints = false

        previewLabel = NSTextField(wrappingLabelWithString: "")
        previewLabel.translatesAutoresizingMaskIntoConstraints = false
        previewLabel.maximumNumberOfLines = 2
        previewLabel.preferredMaxLayoutWidth = 440
        previewLabel.lineBreakMode = .byWordWrapping

        teachingCapButton = NSButton(title: "🎓", target: nil, action: nil)
        teachingCapButton.translatesAutoresizingMaskIntoConstraints = false
        teachingCapButton.isBordered = false
        teachingCapButton.bezelStyle = .rounded
        teachingCapButton.font = NSFont.systemFont(ofSize: 13)
        teachingCapButton.toolTip = "点击或按 Option+/ 查看/收起教学提示"
        teachingCapButton.wantsLayer = true
        teachingCapButton.layer?.cornerRadius = 5
        teachingCapButton.setContentHuggingPriority(.required, for: .horizontal)
        teachingCapButton.setContentCompressionResistancePriority(.required, for: .horizontal)
        teachingCapButton.isHidden = true

        topHeaderRow.addArrangedSubview(previewLabel)
        topHeaderRow.addArrangedSubview(teachingCapButton)

        tipLabel = NSTextField(wrappingLabelWithString: "")
        tipLabel.translatesAutoresizingMaskIntoConstraints = false
        tipLabel.maximumNumberOfLines = 2
        tipLabel.preferredMaxLayoutWidth = 460
        tipLabel.font = NSFont.systemFont(ofSize: 11.5, weight: .regular)
        tipLabel.textColor = NSColor.secondaryLabelColor

        previewStackView.addArrangedSubview(topHeaderRow)
        previewStackView.addArrangedSubview(tipLabel)

        separatorBox = NSBox(frame: .zero)
        separatorBox.boxType = .separator
        separatorBox.translatesAutoresizingMaskIntoConstraints = false

        // T 字下半部分：左列竖排候选（1–5） + 可选竖线 + 右列按需教学提示
        bottomSplitStackView = NSStackView(frame: .zero)
        bottomSplitStackView.orientation = .horizontal
        bottomSplitStackView.alignment = .top
        bottomSplitStackView.spacing = 10
        bottomSplitStackView.translatesAutoresizingMaskIntoConstraints = false

        candidateStackView = NSStackView(frame: .zero)
        candidateStackView.orientation = .vertical
        candidateStackView.alignment = .leading
        candidateStackView.spacing = 3
        candidateStackView.translatesAutoresizingMaskIntoConstraints = false

        verticalSeparatorBox = NSBox(frame: .zero)
        verticalSeparatorBox.boxType = .separator
        verticalSeparatorBox.translatesAutoresizingMaskIntoConstraints = false
        verticalSeparatorBox.isHidden = true

        teachingPanelStack = NSStackView(frame: .zero)
        teachingPanelStack.orientation = .vertical
        teachingPanelStack.alignment = .leading
        teachingPanelStack.spacing = 4
        teachingPanelStack.translatesAutoresizingMaskIntoConstraints = false
        teachingPanelStack.isHidden = true

        teachingHeaderLabel = NSTextField(labelWithString: "🎓 教学提示（⌥/ 收起）")
        teachingHeaderLabel.font = NSFont.systemFont(ofSize: 11.5, weight: .semibold)
        teachingHeaderLabel.textColor = NSColor.controlAccentColor

        teachingBodyLabel = NSTextField(wrappingLabelWithString: "")
        teachingBodyLabel.translatesAutoresizingMaskIntoConstraints = false
        teachingBodyLabel.maximumNumberOfLines = 14
        teachingBodyLabel.preferredMaxLayoutWidth = 280
        teachingBodyLabel.lineBreakMode = .byWordWrapping
        teachingBodyLabel.font = NSFont.systemFont(ofSize: 12, weight: .regular)
        teachingBodyLabel.textColor = NSColor.labelColor

        teachingPanelStack.addArrangedSubview(teachingHeaderLabel)
        teachingPanelStack.addArrangedSubview(teachingBodyLabel)

        bottomSplitStackView.addArrangedSubview(candidateStackView)
        bottomSplitStackView.addArrangedSubview(verticalSeparatorBox)
        bottomSplitStackView.addArrangedSubview(teachingPanelStack)

        rootStackView.addArrangedSubview(previewStackView)
        rootStackView.addArrangedSubview(separatorBox)
        rootStackView.addArrangedSubview(bottomSplitStackView)

        effectView.addSubview(rootStackView)
        NSLayoutConstraint.activate([
            rootStackView.leadingAnchor.constraint(equalTo: effectView.leadingAnchor),
            rootStackView.trailingAnchor.constraint(equalTo: effectView.trailingAnchor),
            rootStackView.topAnchor.constraint(equalTo: effectView.topAnchor),
            rootStackView.bottomAnchor.constraint(equalTo: effectView.bottomAnchor),
            separatorBox.widthAnchor.constraint(equalTo: rootStackView.widthAnchor, constant: -20),
            teachingCapButton.widthAnchor.constraint(greaterThanOrEqualToConstant: 24),
            teachingCapButton.heightAnchor.constraint(equalToConstant: 20),
            verticalSeparatorBox.widthAnchor.constraint(equalToConstant: 1),
            verticalSeparatorBox.heightAnchor.constraint(greaterThanOrEqualToConstant: 44),
        ])

        panel.contentView = effectView

        teachingCapButton.target = self
        teachingCapButton.action = #selector(handleTeachingCapClicked(_:))
    }

    @objc private func handleTeachingCapClicked(_ sender: Any?) {
        onTeachingCapClicked?()
    }

    /// 刷新 T 字双层面板（上栏英文主输出/中文核对/🎓，下左竖排 1–5 候选，下右按需教学提示）并锚定到光标屏幕坐标
    public func update(
        previewText: String,
        previewState: String,
        learningTip: String,
        candidates: [String],
        candidateHint: String = "",
        pageIndex: Int,
        totalPages: Int,
        teachingTip: String = "",
        teachingState: String = "Idle",
        teachingVisible: Bool = false,
        cursorRect: NSRect
    ) {
        let hasPreview = !previewText.isEmpty
        let hasCandidates = !candidates.isEmpty
        let hasHint = !hasCandidates && !candidateHint.isEmpty
        let showTeachingColumn = hasPreview && teachingVisible
        guard hasPreview || hasCandidates || hasHint || showTeachingColumn else {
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

            if previewState == "Ready" {
                teachingCapButton.isHidden = false
                teachingCapButton.layer?.backgroundColor = teachingVisible
                    ? NSColor.controlAccentColor.withAlphaComponent(0.24).cgColor
                    : NSColor.quaternaryLabelColor.cgColor
            } else {
                teachingCapButton.isHidden = true
            }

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
            teachingCapButton.isHidden = true
            previewStackView.isHidden = true
        }

        for arranged in candidateStackView.arrangedSubviews {
            candidateStackView.removeArrangedSubview(arranged)
            arranged.removeFromSuperview()
        }

        let hasLeftColumn = hasCandidates || hasHint
        if hasCandidates {
            for (index, word) in candidates.enumerated() {
                let itemView = makeCandidateItemView(index: index + 1, word: word, isHighlighted: index == 0)
                candidateStackView.addArrangedSubview(itemView)
            }

            if totalPages > 1 {
                let pagerRow = NSStackView(frame: .zero)
                pagerRow.orientation = .horizontal
                pagerRow.alignment = .centerY
                pagerRow.spacing = 6
                if pageIndex > 0 {
                    pagerRow.addArrangedSubview(makePageArrowView(symbol: "◀"))
                }
                let pageLabel = NSTextField(labelWithString: "\(pageIndex + 1)/\(totalPages) · - =")
                pageLabel.font = NSFont.monospacedDigitSystemFont(ofSize: 11, weight: .regular)
                pageLabel.textColor = NSColor.secondaryLabelColor
                pagerRow.addArrangedSubview(pageLabel)
                if pageIndex + 1 < totalPages {
                    pagerRow.addArrangedSubview(makePageArrowView(symbol: "▶"))
                }
                candidateStackView.addArrangedSubview(pagerRow)
            }
            candidateStackView.isHidden = false
        } else if hasHint {
            let hintLabel = NSTextField(wrappingLabelWithString: candidateHint)
            hintLabel.font = NSFont.systemFont(ofSize: 12, weight: .regular)
            hintLabel.textColor = NSColor.secondaryLabelColor
            hintLabel.preferredMaxLayoutWidth = 220
            candidateStackView.addArrangedSubview(hintLabel)
            candidateStackView.isHidden = false
        } else {
            candidateStackView.isHidden = true
        }

        if showTeachingColumn {
            if teachingState == "Generating" {
                teachingBodyLabel.stringValue = "正在生成教学提示…"
                teachingBodyLabel.textColor = NSColor.secondaryLabelColor
            } else if teachingState == "Error" {
                teachingBodyLabel.stringValue = "暂无法生成教学提示，请稍后重试。"
                teachingBodyLabel.textColor = NSColor.systemOrange
            } else {
                teachingBodyLabel.stringValue = teachingTip.isEmpty ? "正在准备教学提示…" : teachingTip
                teachingBodyLabel.textColor = NSColor.labelColor
            }
            teachingPanelStack.isHidden = false
        } else {
            teachingBodyLabel.stringValue = ""
            teachingPanelStack.isHidden = true
        }

        verticalSeparatorBox.isHidden = !(hasLeftColumn && showTeachingColumn)
        let hasBottomSection = hasLeftColumn || showTeachingColumn
        bottomSplitStackView.isHidden = !hasBottomSection
        separatorBox.isHidden = !(hasPreview && hasBottomSection)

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
            "CandidatePanel updated: previewLen=\(previewText.count) state=\(previewState) cands=\(candidates.count) page=\(pageIndex + 1)/\(totalPages) teachingVisible=\(showTeachingColumn)"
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
                    .font: NSFont.systemFont(ofSize: 14.5, weight: isHighlighted ? .semibold : .regular),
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
