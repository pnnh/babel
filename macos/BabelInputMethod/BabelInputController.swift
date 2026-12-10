import Cocoa
import InputMethodKit

@objc(BabelInputController)
public class BabelInputController: IMKInputController {
    private let ipcClient = IpcClient()
    private var hasMarkedText: Bool = false
    private weak var lastClient: (IMKTextInput & NSObjectProtocol)?
    private var lastCursorRect: NSRect = .zero
    private var previewPollTimer: Timer?
    private var currentInputMode: String = "Word"
    private var currentClientAppId: String = "default"

    private func resolveClientAppId(_ client: (IMKTextInput & NSObjectProtocol)?) -> String {
        if let bundleId = client?.bundleIdentifier(), !bundleId.isEmpty {
            return bundleId
        }
        return "default"
    }

    private func resolveCursorRect(for client: (IMKTextInput & NSObjectProtocol)?) -> NSRect {
        var lineHeightRect = NSRect.zero
        if let client = client {
            _ = client.attributes(forCharacterIndex: 0, lineHeightRectangle: &lineHeightRect)
        }
        if lineHeightRect != .zero {
            lastCursorRect = lineHeightRect
        }
        return lineHeightRect != .zero ? lineHeightRect : lastCursorRect
    }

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
                inputMode: result.inputMode,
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
        let appId = resolveClientAppId(client ?? lastClient)
        currentClientAppId = appId

        // 最高优先级：无条件拦截 Option+\（keyCode=42），无论是否处于预编辑态或纯英文直通态
        let hasCtrlOrCmd = !event.modifierFlags.intersection([.command, .control]).isEmpty
        let isOptionBackslash = (keyCode == 42) && !hasCtrlOrCmd
            && event.modifierFlags.contains(.option)
            && !event.modifierFlags.contains(.shift)
        if isOptionBackslash {
            let mods = Int(event.modifierFlags.rawValue)
            guard let result = ipcClient.sendKeyDown(
                keyCode: keyCode,
                characters: "\\",
                modifiers: mods,
                clientAppId: appId
            ) else {
                clearClientMarkedText(client)
                MainActor.assumeIsolated {
                    CandidatePanel.shared.hide()
                }
                return false
            }
            currentInputMode = result.inputMode
            if result.action == "COMMIT_TEXT", let activeClient = client ?? lastClient {
                clearClientMarkedText(activeClient)
                if !result.commitText.isEmpty {
                    activeClient.insertText(result.commitText, replacementRange: NSRange(location: NSNotFound, length: NSNotFound))
                }
            } else {
                clearClientMarkedText(client)
            }
            let rect = resolveCursorRect(for: client ?? lastClient)
            MainActor.assumeIsolated {
                CandidatePanel.shared.hide()
                CandidatePanel.shared.showModeHud(mode: result.inputMode, cursorRect: rect)
            }
            return true
        }

        // 纯英文直通模式：本地直接零 IPC 短路放行（保证 IDE 代码补全与游戏按键零延迟无干扰）
        if currentInputMode == "DirectEnglish" {
            if hasMarkedText {
                clearClientMarkedText(client)
                MainActor.assumeIsolated {
                    CandidatePanel.shared.hide()
                }
            }
            return false
        }

        // 检测到系统/应用快捷键修饰键时清除宿主 Marked Text、隐藏候选窗并重置后端状态，直接透传；
        // 例外：预编辑态下仅按 Option+←/→（按词跳转）、Option+Enter（提交中文核对句）或 Option+/（教学提示）且无 Command/Control 时放行给后端
        let unsupportedMods = event.modifierFlags.intersection([.command, .control, .option])
        let isComposingAltShortcut = hasMarkedText
            && !hasCtrlOrCmd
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

        BabelLogger.event.debug("handleEvent: app=\(appId) mode=\(self.currentInputMode) keyCode=\(keyCode) chars=\(printableChars)")

        guard let result = ipcClient.sendKeyDown(
            keyCode: keyCode,
            characters: printableChars,
            modifiers: modifiers,
            clientAppId: appId
        ) else {
            // IPC 不可达时清理残留预编辑并无感降级为直通英文，严禁丢键
            clearClientMarkedText(client)
            MainActor.assumeIsolated {
                CandidatePanel.shared.hide()
            }
            BabelLogger.event.info("IPC unreachable, passing through")
            return false
        }

        currentInputMode = result.inputMode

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
        let client = sender as? (IMKTextInput & NSObjectProtocol)
        if let client = client {
            lastClient = client
        }
        currentClientAppId = resolveClientAppId(client ?? lastClient)
        BabelLogger.lifecycle.info("activateServer called app=\(self.currentClientAppId)")
        _ = ipcClient.connectIfNeeded()
        if let synced = ipcClient.syncMode(clientAppId: currentClientAppId) {
            currentInputMode = synced.inputMode
        }
        let rect = resolveCursorRect(for: client ?? lastClient)
        let activeMode = currentInputMode
        MainActor.assumeIsolated {
            CandidatePanel.shared.onTeachingCapClicked = { [weak self] in
                self?.handleTeachingCapClicked()
            }
            CandidatePanel.shared.showModeHud(mode: activeMode, cursorRect: rect)
        }
    }

    override public func menu() -> NSMenu! {
        let menu = NSMenu(title: "Babel")
        let items: [(title: String, mode: String)] = [
            ("纯英文直通（En）", "DirectEnglish"),
            ("字词混输（默认）", "Word"),
            ("整句 AI 译写", "Sentence"),
        ]
        for entry in items {
            let item = NSMenuItem(
                title: entry.title,
                action: #selector(handleSelectModeFromMenu(_:)),
                keyEquivalent: ""
            )
            item.representedObject = entry.mode
            item.target = self
            item.state = (entry.mode == currentInputMode) ? .on : .off
            menu.addItem(item)
        }
        return menu
    }

    @objc private func handleSelectModeFromMenu(_ sender: NSMenuItem) {
        guard let targetMode = sender.representedObject as? String else {
            return
        }
        let appId = resolveClientAppId(self.client() ?? lastClient)
        currentClientAppId = appId
        if let result = ipcClient.syncMode(clientAppId: appId, requestedMode: targetMode) {
            currentInputMode = result.inputMode
            if result.action == "COMMIT_TEXT", let activeClient = self.client() ?? lastClient {
                clearClientMarkedText(activeClient)
                if !result.commitText.isEmpty {
                    activeClient.insertText(result.commitText, replacementRange: NSRange(location: NSNotFound, length: NSNotFound))
                }
            } else {
                clearClientMarkedText(self.client() ?? lastClient)
            }
            let rect = resolveCursorRect(for: self.client() ?? lastClient)
            MainActor.assumeIsolated {
                CandidatePanel.shared.hide()
                CandidatePanel.shared.showModeHud(mode: result.inputMode, cursorRect: rect)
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

