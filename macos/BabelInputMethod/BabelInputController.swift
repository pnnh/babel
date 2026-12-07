import Cocoa
import InputMethodKit

@objc(BabelInputController)
public class BabelInputController: IMKInputController {
    private let ipcClient = IpcClient()
    private var hasMarkedText: Bool = false
    private weak var lastClient: (IMKTextInput & NSObjectProtocol)?
    private var lastCursorRect: NSRect = .zero
    private var previewPollTimer: Timer?

    private func stopPreviewPolling() {
        previewPollTimer?.invalidate()
        previewPollTimer = nil
    }

    private func startOrUpdatePreviewPolling(previewState: String, teachingState: String) {
        let needsPolling = hasMarkedText &&
            (previewState == "Debouncing" || previewState == "Generating" || previewState == "Stale" ||
             teachingState == "Generating")
        if !needsPolling {
            stopPreviewPolling()
            return
        }
        if previewPollTimer == nil {
            previewPollTimer = Timer.scheduledTimer(
                timeInterval: 0.12,
                target: self,
                selector: #selector(handlePreviewPollTimer(_:)),
                userInfo: nil,
                repeats: true
            )
        }
    }

    private func renderPanel(from result: KeyDownResult, cursorRect: NSRect) {
        MainActor.assumeIsolated {
            CandidatePanel.shared.update(
                previewText: result.previewText,
                previewState: result.previewState,
                learningTip: result.learningTip,
                candidates: result.candidates,
                candidateHint: result.candidateHint,
                pageIndex: result.pageIndex,
                totalPages: result.totalPages,
                teachingTip: result.teachingTip,
                teachingState: result.teachingState,
                teachingVisible: result.teachingVisible,
                cursorRect: cursorRect
            )
        }
    }

    private func handleTeachingCapClicked() {
        guard hasMarkedText, let result = ipcClient.requestTeachingTip() else {
            return
        }
        guard result.action == "UPDATE_PREEDIT", !result.markedText.isEmpty else {
            return
        }
        renderPanel(from: result, cursorRect: lastCursorRect)
        startOrUpdatePreviewPolling(previewState: result.previewState, teachingState: result.teachingState)
    }

    @objc private func handlePreviewPollTimer(_ timer: Timer) {
        guard hasMarkedText else {
            stopPreviewPolling()
            return
        }
        guard let polled = ipcClient.pollPreview() else {
            stopPreviewPolling()
            return
        }
        guard polled.action == "UPDATE_PREEDIT", !polled.markedText.isEmpty else {
            stopPreviewPolling()
            return
        }
        renderPanel(from: polled, cursorRect: lastCursorRect)
        if polled.previewState != "Debouncing" && polled.previewState != "Generating" && polled.previewState != "Stale"
            && polled.teachingState != "Generating" {
            stopPreviewPolling()
        }
    }

    private func clearClientMarkedText(_ client: (IMKTextInput & NSObjectProtocol)?) {
        stopPreviewPolling()
        let target = client ?? self.client() ?? lastClient
        guard hasMarkedText, let activeClient = target else {
            hasMarkedText = false
            return
        }
        let empty = NSAttributedString(string: "")
        activeClient.setMarkedText(
            empty,
            selectionRange: NSRange(location: 0, length: 0),
            replacementRange: NSRange(location: NSNotFound, length: NSNotFound)
        )
        hasMarkedText = false
        BabelLogger.event.debug("Cleared client markedText")
    }

    override public func handle(_ event: NSEvent!, client sender: Any!) -> Bool {
        guard let event = event, event.type == .keyDown else {
            return false
        }

        let client = (sender as? (IMKTextInput & NSObjectProtocol)) ?? self.client()
        if let client = client {
            lastClient = client
        }

        // 安全输入检测：若系统开启安全输入（如密码输入框），强制清理预编辑并直通
        if IsSecureEventInputEnabled() {
            clearClientMarkedText(client)
            BabelLogger.event.info("SecureEventInput enabled, passing through keystroke")
            return false
        }

        let keyCode = Int(event.keyCode)

        // 检测到系统/应用快捷键修饰键时清除宿主 Marked Text、隐藏候选窗并重置后端状态，直接透传；
        // 例外：预编辑态下仅按 Option+←/→（按词跳转）、Option+Enter（提交中文核对句）或 Option+/（教学提示）且无 Command/Control 时放行给后端
        let unsupportedMods = event.modifierFlags.intersection([.command, .control, .option])
        let isComposingAltShortcut = hasMarkedText
            && event.modifierFlags.intersection([.command, .control]).isEmpty
            && event.modifierFlags.contains(.option)
            && (keyCode == 123 || keyCode == 124 || keyCode == 36 || keyCode == 76 || keyCode == 44)
        if !unsupportedMods.isEmpty && !isComposingAltShortcut {
            clearClientMarkedText(client)
            MainActor.assumeIsolated {
                CandidatePanel.shared.hide()
            }
            ipcClient.sendReset()
            return false
        }
        let rawChars = event.characters ?? ""
        // 清洗控制字符（如 Backspace \u{08}、Delete \u{7f}、Return \r 及功能键私用区），避免透传或污染组合串
        let printableChars = String(rawChars.unicodeScalars.filter { scalar in
            scalar.value >= 0x20 && scalar.value <= 0x7E
        })
        let modifiers = Int(event.modifierFlags.rawValue)

        BabelLogger.event.debug("handleEvent: keyCode=\(keyCode) chars=\(printableChars)")

        guard let result = ipcClient.sendKeyDown(keyCode: keyCode, characters: printableChars, modifiers: modifiers) else {
            // IPC 不可达时清理残留预编辑并无感降级为直通英文，严禁丢键
            clearClientMarkedText(client)
            MainActor.assumeIsolated {
                CandidatePanel.shared.hide()
            }
            BabelLogger.event.info("IPC unreachable, passing through")
            return false
        }

        guard let activeClient = client else {
            return result.consumed
        }

        if result.action == "UPDATE_PREEDIT" {
            if result.markedText.isEmpty {
                clearClientMarkedText(activeClient)
                MainActor.assumeIsolated {
                    CandidatePanel.shared.hide()
                }
            } else {
                let markedString = NSAttributedString(
                    string: result.markedText,
                    attributes: [
                        .underlineStyle: NSUnderlineStyle.single.rawValue,
                    ]
                )
                let utf16Len = (result.markedText as NSString).length
                let safeCursor = (result.cursorPosition >= 0 && result.cursorPosition <= utf16Len)
                    ? result.cursorPosition
                    : utf16Len
                activeClient.setMarkedText(
                    markedString,
                    selectionRange: NSRange(location: safeCursor, length: 0),
                    replacementRange: NSRange(location: NSNotFound, length: NSNotFound)
                )
                hasMarkedText = true
                BabelLogger.event.debug("Updated markedText: \(result.markedText)")

                if result.previewText.isEmpty && result.candidates.isEmpty && result.candidateHint.isEmpty {
                    MainActor.assumeIsolated {
                        CandidatePanel.shared.hide()
                    }
                    stopPreviewPolling()
                } else {
                    var lineHeightRect = NSRect.zero
                    _ = activeClient.attributes(forCharacterIndex: 0, lineHeightRectangle: &lineHeightRect)
                    lastCursorRect = lineHeightRect
                    renderPanel(from: result, cursorRect: lineHeightRect)
                    startOrUpdatePreviewPolling(previewState: result.previewState, teachingState: result.teachingState)
                }
            }
        } else if result.action == "COMMIT_TEXT" {
            hasMarkedText = false
            stopPreviewPolling()
            MainActor.assumeIsolated {
                CandidatePanel.shared.hide()
            }
            // 原子化上屏最终文本，无需剪贴板中转
            activeClient.insertText(result.commitText, replacementRange: NSRange(location: NSNotFound, length: NSNotFound))
            BabelLogger.commit.info("Committed text via insertText: \(result.commitText)")
        }

        return result.consumed
    }

    override public func activateServer(_ sender: Any!) {
        super.activateServer(sender)
        if let client = sender as? (IMKTextInput & NSObjectProtocol) {
            lastClient = client
        }
        BabelLogger.lifecycle.info("activateServer called")
        _ = ipcClient.connectIfNeeded()
        MainActor.assumeIsolated {
            CandidatePanel.shared.onTeachingCapClicked = { [weak self] in
                self?.handleTeachingCapClicked()
            }
        }
    }

    override public func deactivateServer(_ sender: Any!) {
        BabelLogger.lifecycle.info("deactivateServer called")
        stopPreviewPolling()
        clearClientMarkedText(sender as? (IMKTextInput & NSObjectProtocol))
        MainActor.assumeIsolated {
            CandidatePanel.shared.hide()
        }
        ipcClient.sendReset()
        super.deactivateServer(sender)
    }

    override public func commitComposition(_ sender: Any!) {
        BabelLogger.lifecycle.info("commitComposition called")
        stopPreviewPolling()
        clearClientMarkedText(sender as? (IMKTextInput & NSObjectProtocol))
        MainActor.assumeIsolated {
            CandidatePanel.shared.hide()
        }
        ipcClient.sendReset()
    }
}

