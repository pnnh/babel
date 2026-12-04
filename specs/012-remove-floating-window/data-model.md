# Data Model 变更：`012-remove-floating-window`

本特性仅移除早期浮窗、全局热键与模拟粘贴注入相关的实体与状态字段；快流词典/格网模型、慢流预览/学习提示模型、主窗口工作台状态以及系统输入法 IPC 会话数据结构全部保持不变。

---

### 一、移除的实体与枚举

| 实体 / 枚举 | 原属位置 | 移除原因（对应需求） |
| :--- | :--- | :--- |
| `FloatingSessionState`（`Hidden`/`Invoked`/`Editing`/`Confirmed`/`Cancelled`/`ModelUnavailable`） | `babel/src/session/SessionController.h` | 仅服务于浮窗显隐与状态流转（`FR-001`） |
| `SessionController::CloseReason`（`Confirmed`/`Cancelled`） | `babel/src/session/SessionController.h` | 仅作为已移除信号 `sessionClosed` 的参数（`FR-001`） |
| `TargetFocusContext`（窗口句柄/标题/PID 焦点快照） | `babel/src/focus/FocusContext.h` | 仅用于浮窗呼出与模拟粘贴校验（`FR-003`） |
| `HotkeyBinding` 与 `GlobalHotkey` 抽象 | `babel/src/hotkey/{HotkeyBinding,GlobalHotkey}.h` | 仅用于浮窗全局快捷键呼出/收起（`FR-002`） |
| `InjectionOutcome` / `InjectionAttemptResult` 与 `PasteInjector` 抽象 | `babel/src/inject/{InjectionResult,PasteInjector}.h` | 仅用于跨进程模拟粘贴回填与“请手动粘贴”降级判定（`FR-003`） |

---

### 二、精简的宿主实体字段（`SessionController`）

- **移除字段**：
  - `m_state` (`FloatingSessionState`)
  - `m_targetFocus` (`TargetFocusContext`)
  - `m_manualPasteHintVisible` (`bool`)
  - `m_pasteInjector` (`std::unique_ptr<PasteInjector>`)
  - `m_globalHotkey` (`std::unique_ptr<GlobalHotkey>`)
  - `m_trayIcon` (`std::unique_ptr<QSystemTrayIcon>`)
  - `m_hotkeyFailureNoticeShown` (`bool`)
- **完整保留字段**：
  - `m_rawDraft` (`RawDraftText`)、`m_normalizedCandidate` (`NormalizedCandidateText`)、`m_outputPreview` (`StandardOutputPreview`)
  - `m_learningTipText`、`m_learningTipVisible`、`m_learningTipEnabled`
  - `m_modelAvailable`、`m_settingsVisible`、`m_modelRuntimeState` (`ActiveModelRuntimeState`)、`m_speculativeDecodingNoticeText`、`m_speculativeDecodingEnabled`
  - `m_fastCorrector`、`m_debounceScheduler`、`m_llmEngine`、`m_clipboardWriter`、`m_pollTimer`
  - 主窗口工作台与统一 IME 缓冲：`m_imeComposingText`、`m_overrideTokens`、`m_manualOverrides`、`m_debugPreviewText`、`m_candidatePageIndex`、`m_candidatesDismissedByEsc`、`m_lastCandidateText`、`m_lastAnchorTokenIndex`、`m_mainWindowVisible`、`m_workbenchCommittedText`、`m_workbenchHistory`

---

### 三、主窗口激活守卫模型简化（`ApplicationActivateFilter`）

- **状态流转简化**：`main.cpp` 中点击系统 Dock / 应用图标触发激活时，前置主窗口的前置条件由
  - 改造前：`pastDaemonGrace && sessionState() == FloatingSessionState::Hidden`
  - 改造后：`pastDaemonGrace`（仅保留 `--daemon` 冷启动 600ms 宽限期，不阻塞正常主窗口激活，`FR-007`）
