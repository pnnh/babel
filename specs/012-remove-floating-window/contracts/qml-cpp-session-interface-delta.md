# Interface Contract Delta: QML ↔ `SessionController` (`012-remove-floating-window`)

本契约记录 `SessionController` 暴露给 QML 与 C++ 测试入口的接口删减增量。

---

### 一、移除的公开成员（`SessionController`）

| 类别 | 移除符号 | 说明 |
| :--- | :--- | :--- |
| Enum | `FloatingSessionState` | 浮窗生命周期枚举，随浮窗一并移除（`FR-001`） |
| Enum | `SessionController::CloseReason` | 原 `sessionClosed()` 参数枚举，一并移除（`FR-001`） |
| Q_PROPERTY | `manualPasteHintVisible` | 模拟粘贴失败“请手动粘贴”提示状态（`FR-003`） |
| Method | `sessionState()`、`setPasteInjector()`、`setGlobalHotkey()` | 浮窗状态读取与热键/粘贴依赖注入入口（`FR-001`–`FR-003`） |
| Q_INVOKABLE / Slot | `confirm()`、`cancel()`、`onHotkeyToggled()` | 仅由 `FloatingWindow.qml` 与 `GlobalHotkey` 触发的浮窗确认/取消/呼出槽函数（`FR-001`、`FR-002`） |
| Signal | `sessionInvoked()`、`sessionClosed(...)`、`manualPasteHintVisibleChanged()` | 仅向 `FloatingWindow.qml` 与浮窗测试发送的信号（`FR-001`–`FR-003`） |

---

### 二、移除的 QML 视图

- `babel/content/FloatingWindow.qml`：整体移除，宿主 `babel/content/Main.qml` 中不再声明 `floatingWindow`。

---

### 三、保持完整不变的契约（程序主窗口工作台 + macOS 系统输入法 IPC）

1. **主窗口工作台 Q_PROPERTY**：
   - `rawInputSlotText`、`outputPreviewText`、`outputPreviewState`、`learningTipText`、`learningTipVisible`、`modelAvailable`
   - `currentModelName`、`modelSwitching`、`availableModels`、`recommendedProfiles`、`fallbackNoticeText`、`settingsVisible`、`recommendedDraftProfiles`、`speculativeDecodingNoticeText`、`speculativeDecodingEnabled`、`learningTipEnabled`
   - `currentCandidates`、`currentCandidatePage`、`totalCandidatePages`、`hasPreviousCandidatePage`、`hasNextCandidatePage`、`debugPreviewText`、`mainWindowVisible`、`workbenchCommittedText`、`workbenchHistory`
   - `composingPreeditText`、`candidateList`、`candidatePageIndex`、`candidateTotalPages`
2. **主窗口工作台 Q_INVOKABLE / Slot**：
   - `submitKeystrokes(text, cursorPosition)`、`selectCandidate(number)`、`previousCandidatePage()`、`nextCandidatePage()`、`dismissCandidates()`
   - `requestShowMainWindow()`、`confirmWorkbench()`、`clearWorkbenchHistory()`、`resetImeSession()`
   - `openSettings()`、`closeSettings()`、`switchModel(filePath)`、`pollSlowPath()`
3. **系统输入法 IPC 通道（`UnixDomainSocketServer` ↔ `BabelServer.swift`）**：
   - `handleImeKeyDown(keyCode, characters, modifiers)`、`pollImePreview()`、`resetImeSession()` 及其全部 JSON-RPC 消息格式保持 **0 改动**。
4. **单元测试构造与注入入口**：
   - 保留 `setFastCorrector()`、`setSharedFastCorrector()`、`setDebounceScheduler()`、`setLlmEngine()`、`setClipboardWriter()`、`setMainWindowVisible()`。
