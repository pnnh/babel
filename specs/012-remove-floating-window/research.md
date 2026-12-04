# Phase 0 技术研究：`012-remove-floating-window`

本文件针对移除早期 Demo 浮窗与全局热键回填模块开展源码依赖审计，明确删除边界与保留边界（原则 IV 内部重构细节无需额外决策）。

---

### 研究 1：`ClipboardWriter` 与 `babel/src/inject/` 的拆分处理
- **Decision**：删除 `babel/src/inject/PasteInjector.h`、`PasteInjector_mac.mm`、`PasteInjector_win.cpp`、`PasteInjector_x11.cpp`、`InjectionResult.h` 及 `tests/inject/`；保留 `babel/src/inject/ClipboardWriter.{h,cpp}`（原地保留目录或维持引用路径）。
- **Rationale**：经全仓排查，主窗口工作台 `SessionController::confirmWorkbench()`（`babel/src/session/SessionController.cpp:938`）依赖 `ClipboardWriter::write()` 将已确认文本写入系统剪贴板（对应 `FR-005`）；而 `PasteInjector` 与 `InjectionResult` 仅服务于早期浮窗 `confirm()` 后的跨窗口模拟粘贴。按最小必要修改原则（原则 V），原地保留 `ClipboardWriter` 不做多余目录搬迁。
- **Alternatives considered**：将 `ClipboardWriter` 迁往 `babel/src/session/` 并删除整个 `inject/` 目录 —— 属于非必需搬迁，增加额外改动面，已放弃。

### 研究 2：`babel/src/focus/` 焦点上下文模块处理
- **Decision**：整体删除 `babel/src/focus/FocusContext.h` 与 `babel/src/focus/FocusContext.cpp`。
- **Rationale**：全仓检索 `FocusContext` / `TargetFocusContext` / `captureCurrentFocus`，仅被 `PasteInjector*` 与 `SessionController::m_targetFocus` 引用；macOS 系统输入法通过 IMKit / `UnixDomainSocketServer` 通道直连宿主文本区，不依赖桌面进程侧前台窗口焦点抓取。
- **Alternatives considered**：保留占位空结构 —— 徒留死代码，不符合减负目标。

### 研究 3：`babel/src/hotkey/`、热键失败托盘通知及平台系统框架链接清理
- **Decision**：
  1. 整体删除 `babel/src/hotkey/`（`GlobalHotkey.h`、`HotkeyBinding.h`、`GlobalHotkey_mac.mm`、`GlobalHotkey_win.cpp`、`GlobalHotkey_x11.cpp`）及 `tests/hotkey/GlobalHotkeyTest.cpp`；
  2. 移除 `SessionController` 中仅用于播报全局热键注册失败的系统托盘通知（`m_trayIcon`、`m_hotkeyFailureNoticeShown`）；
  3. 清理 `babel/src/CMakeLists.txt` 中仅服务于全局热键/模拟粘贴的底层平台库链接（macOS `"-framework ApplicationServices" "-framework Carbon" "-framework AppKit"`、Linux `X11` / `X11_Xtst` / `BABEL_HAVE_X11`），保留 `tests/CMakeLists.txt` 的 macOS ad-hoc `codesign` 逻辑。
- **Rationale**：经全仓检索，整个 `babel/src/` 中只有 `PasteInjector_mac.mm`、`FocusContext.cpp`、`GlobalHotkey_mac.mm` 使用了上述 macOS 系统框架，只有 `GlobalHotkey_x11.cpp` / `PasteInjector_x11.cpp` / `FocusContext.cpp` 使用了 X11/XTest；`UnixDomainSocketServer`、Qt6 界面、FastCorrector、LlmEngine 均不依赖它们。`QSystemTrayIcon` 仅用于 `SessionController::bootstrapPlatformDefaults()` 在全局热键注册失败时弹警告（`SessionController.cpp:233-243`）。保留 `tests/CMakeLists.txt` 的 ad-hoc `codesign` 可继续保障 Qt6/llama.cpp 测试二进制在本地沙箱正常运行。
- **Alternatives considered**：保留 `Carbon`/`AppKit` 链接与 `m_trayIcon` —— 保留已无任何调用方的热键失败提示图标与系统权限耦合框架会产生无效维护面，已否决。

### 研究 4：`SessionController`、`main.cpp` 与 QML 宿主收敛
- **Decision**：
  - `babel/content/FloatingWindow.qml`：删除文件。
  - `babel/content/Main.qml`：移除 `property Window floatingWindow: FloatingWindow { ... }`，仅保留 `mainWindow`（`workbenchMainWindow`）与 `SettingsPanel`。
  - `babel/main.cpp`：`ApplicationActivateFilter::tryActivateMainWindow()` 移除 `sessionState() == FloatingSessionState::Hidden` 判断，仅保留 `--daemon` 600ms 启动宽限期守卫，确保点击 Dock/应用图标始终激活并前置主窗口工作台。
  - `SessionController`：移除 `FloatingSessionState`、`CloseReason`、`manualPasteHintVisible`、`sessionState()`、`setPasteInjector()`、`setGlobalHotkey()`、`invoke()`（已体现为 `onHotkeyToggled()`）、`confirm()`、`cancel()`、`onHotkeyToggled()`、`sessionInvoked`、`sessionClosed`、`manualPasteHintVisibleChanged`、`m_state`、`m_targetFocus`、`m_pasteInjector`、`m_globalHotkey`、`m_trayIcon`、`m_hotkeyFailureNoticeShown`。
  - **保留不变**：`submitKeystrokes()`、`selectCandidate()`、`previousCandidatePage()`、`nextCandidatePage()`、`dismissCandidates()`、`requestShowMainWindow()`、`confirmWorkbench()`、`clearWorkbenchHistory()`、`resetImeSession()`、`openSettings()`、`closeSettings()`、`switchModel()`、`handleImeKeyDown()`、`pollImePreview()` 及全部工作台/慢流/模型设置/IMKit 属性与信号（`SessionController::bootstrapPlatformDefaults()`、`resetSessionData()` 继续正常为工作台与 IMKit 服务）。
- **Rationale**：完整满足 `FR-001`–`FR-007`，且不改变任何工作台或 macOS 系统输入法接口契约。

### 研究 5：测试套件收敛策略
- **Decision**：
  - 删除纯浮窗模块测试：`tests/hotkey/GlobalHotkeyTest.cpp`、`tests/inject/*`、`tests/session/ManualPasteHintTest.cpp`；
  - 更新 `tests/session/SessionControllerTest.cpp` 与 `tests/session/ModelUnavailableTest.cpp`：删除针对浮窗 `confirm()`/`cancel()`/`manualPasteHintVisible`/`TargetFocus`/`onHotkeyToggled()` 的用例，将 `ModelUnavailableTest` 改写为通过公开工作台 API（`modelAvailable()`、`submitKeystrokes()`、`outputPreviewState()`、`confirmWorkbench()`）直接验证“模型缺失时快流与工作台正常运作、慢流保持 Idle”，将 `ResetSessionDataClearsLearningTipFields` 改写为经由 `confirmWorkbench()` 验证会话重置对学习提示字段的清空行为。
- **Rationale**：确保所有核心非浮窗行为（含 `FR-004`–`FR-006` 与模型不可用降级）在移除浮窗后仍拥有 100% 自动化测试覆盖，且无因断言已删 API 导致的编译失败（符合 `FR-008` 与 `SC-001`）。
