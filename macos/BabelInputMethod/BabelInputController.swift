import Cocoa
import InputMethodKit

@objc(BabelInputController)
public class BabelInputController: IMKInputController {
    /// Apple IMKTextInput 标准空范围哨兵：location=NSNotFound 时 length 必须为 0，
    /// 避免部分宿主编辑器将 length=NSNotFound 误解析为大范围替换而误删光标前已上屏内容
    private static let kNotFoundRange = NSRange(location: NSNotFound, length: 0)

    private let ipcClient = IpcClient()
    private var hasMarkedText: Bool = false
    private weak var lastClient: (IMKTextInput & NSObjectProtocol)?
    private var lastCursorRect: NSRect = .zero
    private var previewPollTimer: Timer?
    private var currentInputMode: String = "Word"
    private var currentClientAppId: String = "default"

    private func describeClientState(_ client: (IMKTextInput & NSObjectProtocol)?) -> String {
        guard let client = client else {
            return "client=nil hasMarked=\(hasMarkedText)"
        }
        let sel = client.selectedRange()
        let mk = client.markedRange()
        return "sel=(\(sel.location),\(sel.length)) mk=(\(mk.location),\(mk.length)) hasMarked=\(hasMarkedText)"
    }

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
        let beforeState = describeClientState(activeClient)
        let empty = NSAttributedString(string: "")
        activeClient.setMarkedText(
            empty,
            selectionRange: NSRange(location: 0, length: 0),
            replacementRange: Self.kNotFoundRange
        )
        hasMarkedText = false
        let afterState = describeClientState(activeClient)
        BabelLogger.event.debug("clearClientMarkedText: before=[\(beforeState, privacy: .public)] after=[\(afterState, privacy: .public)]")
        BabelLogger.logImk("imk", "clearClientMarkedText app=\(currentClientAppId) before=[\(beforeState)] after=[\(afterState)]")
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
                    let beforeState = describeClientState(activeClient)
                    activeClient.insertText(result.commitText, replacementRange: Self.kNotFoundRange)
                    let afterState = describeClientState(activeClient)
                    BabelLogger.logImk("commit", "Option+\\ insertText app=\(appId) len=\(result.commitText.count) before=[\(beforeState)] after=[\(afterState)]")
                }
            } else {
                clearClientMarkedText(client)
            }
            let rect = resolveCursorRect(for: client ?? lastClient)
            MainActor.assumeIsolated {
                CandidatePanel.shared.hide()
                CandidatePanel.shared.showModeHud(mode: result.inputMode, cursorRect: rect)
            }
            BabelLogger.logImk("lifecycle", "Option+\\ toggled app=\(appId) mode=\(result.inputMode)")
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

        BabelLogger.event.debug("handleEvent: app=\(appId, privacy: .public) mode=\(self.currentInputMode, privacy: .public) keyCode=\(keyCode) chars=\(printableChars, privacy: .public) \(self.describeClientState(client), privacy: .public)")

        guard let result = ipcClient.sendKeyDown(
            keyCode: keyCode,
            characters: printableChars,
            modifiers: modifiers,
            clientAppId: appId
        ) else {
            let clientState = describeClientState(client)
            if hasMarkedText && ipcClient.lastFailureWasTimeout {
                // 预编辑态下若仅因单次 IPC 超时失败，保留当前预编辑与光标状态并消费本次事件，严禁清掉已有 preedit 或透传破坏正文
                BabelLogger.event.error("IPC timeout while composing, preserving markedText app=\(appId, privacy: .public) keyCode=\(keyCode) \(clientState, privacy: .public)")
                BabelLogger.logImk("ipc", "IPC timeout during preedit app=\(appId) keyCode=\(keyCode) \(clientState) -> consumed=true")
                return true
            }
            // daemon 不可达或本无预编辑态时清理残留并降级为直通英文，严禁丢键
            clearClientMarkedText(client)
            MainActor.assumeIsolated {
                CandidatePanel.shared.hide()
            }
            BabelLogger.event.info("IPC unreachable (timeout=\(self.ipcClient.lastFailureWasTimeout)), passing through app=\(appId, privacy: .public) keyCode=\(keyCode) \(clientState, privacy: .public)")
            BabelLogger.logImk("ipc", "IPC unreachable app=\(appId) keyCode=\(keyCode) timeout=\(ipcClient.lastFailureWasTimeout) \(clientState) -> passthrough")
            return false
        }

        currentInputMode = result.inputMode

        guard let activeClient = client else {
            BabelLogger.logImk("imk", "handle result without activeClient app=\(appId) mode=\(result.inputMode) keyCode=\(keyCode) action=\(result.action) consumed=\(result.consumed)")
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
                let beforeState = describeClientState(activeClient)
                activeClient.setMarkedText(
                    markedString,
                    selectionRange: NSRange(location: safeCursor, length: 0),
                    replacementRange: Self.kNotFoundRange
                )
                hasMarkedText = true
                let afterState = describeClientState(activeClient)
                BabelLogger.event.debug("setMarkedText: app=\(appId, privacy: .public) len=\(utf16Len) cursor=\(safeCursor) before=[\(beforeState, privacy: .public)] after=[\(afterState, privacy: .public)]")
                BabelLogger.logImk("imk", "UPDATE_PREEDIT app=\(appId) mode=\(result.inputMode) keyCode=\(keyCode) markedLen=\(utf16Len) cursor=\(safeCursor) before=[\(beforeState)] after=[\(afterState)]")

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
            let beforeState = describeClientState(activeClient)
            // 原子化上屏最终文本，无需剪贴板中转
            activeClient.insertText(result.commitText, replacementRange: Self.kNotFoundRange)
            let afterState = describeClientState(activeClient)
            BabelLogger.commit.info("insertText: app=\(appId, privacy: .public) len=\(result.commitText.count) before=[\(beforeState, privacy: .public)] after=[\(afterState, privacy: .public)]")
            BabelLogger.logImk("commit", "COMMIT_TEXT app=\(appId) mode=\(result.inputMode) keyCode=\(keyCode) commitLen=\(result.commitText.count) before=[\(beforeState)] after=[\(afterState)]")
        } else {
            BabelLogger.logImk("imk", "NONE app=\(appId) mode=\(result.inputMode) keyCode=\(keyCode) consumed=\(result.consumed) \(describeClientState(activeClient))")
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
        let clientState = describeClientState(client ?? lastClient)
        BabelLogger.lifecycle.info("activateServer called app=\(self.currentClientAppId, privacy: .public) \(clientState, privacy: .public)")
        BabelLogger.logImk("lifecycle", "activateServer app=\(currentClientAppId) \(clientState)")
        _ = ipcClient.connectIfNeeded()
        if let synced = ipcClient.syncMode(clientAppId: currentClientAppId) {
            currentInputMode = synced.inputMode
        }
        MainActor.assumeIsolated {
            CandidatePanel.shared.onTeachingCapClicked = { [weak self] in
                self?.handleTeachingCapClicked()
            }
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
                    let beforeState = describeClientState(activeClient)
                    activeClient.insertText(result.commitText, replacementRange: Self.kNotFoundRange)
                    let afterState = describeClientState(activeClient)
                    BabelLogger.logImk("commit", "Menu switch insertText app=\(appId) len=\(result.commitText.count) before=[\(beforeState)] after=[\(afterState)]")
                }
            } else {
                clearClientMarkedText(self.client() ?? lastClient)
            }
            let rect = resolveCursorRect(for: self.client() ?? lastClient)
            MainActor.assumeIsolated {
                CandidatePanel.shared.hide()
                CandidatePanel.shared.showModeHud(mode: result.inputMode, cursorRect: rect)
            }
            BabelLogger.logImk("lifecycle", "Menu switched app=\(appId) mode=\(result.inputMode)")
        }
    }

    override public func deactivateServer(_ sender: Any!) {
        let targetClient = (sender as? (IMKTextInput & NSObjectProtocol)) ?? lastClient
        BabelLogger.lifecycle.info("deactivateServer called app=\(self.currentClientAppId, privacy: .public) \(self.describeClientState(targetClient), privacy: .public)")
        BabelLogger.logImk("lifecycle", "deactivateServer app=\(currentClientAppId) \(describeClientState(targetClient))")
        stopPreviewPolling()
        clearClientMarkedText(sender as? (IMKTextInput & NSObjectProtocol))
        MainActor.assumeIsolated {
            CandidatePanel.shared.hide()
        }
        ipcClient.sendReset()
        super.deactivateServer(sender)
    }

    override public func commitComposition(_ sender: Any!) {
        let targetClient = (sender as? (IMKTextInput & NSObjectProtocol)) ?? lastClient
        BabelLogger.lifecycle.info("commitComposition called app=\(self.currentClientAppId, privacy: .public) \(self.describeClientState(targetClient), privacy: .public)")
        BabelLogger.logImk("lifecycle", "commitComposition app=\(currentClientAppId) \(describeClientState(targetClient))")
        stopPreviewPolling()
        clearClientMarkedText(sender as? (IMKTextInput & NSObjectProtocol))
        MainActor.assumeIsolated {
            CandidatePanel.shared.hide()
        }
        ipcClient.sendReset()
    }
}

