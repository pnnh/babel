# 技术调研与架构决策: 桌面工作台设置页分离、系统输入法 T 字布局与按需教学提示面板

**Feature**: `024-ui-redesign-and-teaching-panel` | **Date**: 2026-12-07

---

## 1. 桌面工作台内置设置页复用决策

### 调研结论
[SessionController.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.h#L57) 与 [SessionController.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.h#L211-L215) 已经完整实现 `settingsVisible`、`openSettings()` 与 `closeSettings()` 属性和槽；[SettingsPanel.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/SettingsPanel.qml#L10-L56) 已内置 `embeddedMode` 布尔开关——当 `embeddedMode == false` 时自动显示右上角「返回」按钮并绑定 `SessionController.closeSettings()`。

### 设计选择
- [Main.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/Main.qml) 无需发明新的设置状态机：只需在主视图右上角增加齿轮图标按钮（⚙️）调用 `SessionController.openSettings()`，并将主视图与 `SettingsPanel { anchors.fill: parent; anchors.margins: 12; embeddedMode: false }` 置于同一 `mainWindow` 内通过 `visible: !SessionController.settingsVisible` / `visible: SessionController.settingsVisible` 互斥切换。
- 主视图采用条件隐藏而非销毁重建（`WorkbenchPane` 与 `TextEdit` 始终存活），从设置页点击「返回」后 100% 保留原有 `workbenchInput.text`、光标位置、纠偏覆盖及历史列表；切回主视图时可重新调用 `workbenchInput.forceActiveFocus()`。

---

## 2. 候选单页数量由 9 调整为 5 的全局影响面分析

### 调研结论
在代码库检索 `kImeCandidatePageSize` 可知：
1. 定义位置：[SessionController.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.h#L94) `static constexpr int kImeCandidatePageSize = 9;`；
2. IPC 同步引用：[UnixDomainSocketServer.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/ipc/UnixDomainSocketServer.h#L26) `kCandidatePageSize` 直接别名 `SessionController::kImeCandidatePageSize`；
3. 核心分页/选词依赖：[SessionController.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.cpp#L933-L1009) 的 `totalCandidatePages()`、`currentCandidates()`、`selectCandidate(number)`、`candidateList()` 与 `buildImePreeditResponse()` 全部以该常量驱动；
4. `SessionController::handleImeKeyEvent` 中数字选词检查需确认是否硬编码 `'1'..'9'`，实现时需保证以 `kImeCandidatePageSize` 为上限（`number <= kImeCandidatePageSize`），使系统输入法按下 `6–9` 时不再误触发选词；
5. 工作台 QML [Main.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/Main.qml#L168-L173) 存在 `Qt.Key_1..Qt.Key_9` 与 `emptyCandHint` 提示文案 `"1–9 选词"`，调整为 `Qt.Key_1..Qt.Key_5` 及 `"1–5 选词"` 后与底层保持严格一致；
6. 既有单元/IPC 测试中存在明确断言 `9` 项的用例：
   - [SessionControllerTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/session/SessionControllerTest.cpp#L510)（`ASSERT_EQ(controller.currentCandidates().size(), 9);`）
   - [IpcProtocolTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/ipc/IpcProtocolTest.cpp#L143) 与 [IpcProtocolTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/ipc/IpcProtocolTest.cpp#L323)（`ASSERT_EQ(..., 9u);`）
   由于用户在需求阶段第 2 题明确选择将每页展示数量由 `9` 改为 `5`，这三处测试断言随授权规格变更更新为 `5` 并补充 5 项分页/第 6 项在下一页的边界断言，完全合规且在 `plan.md` 中显式列明。

---

## 3. 按需教学提示的并发线程安全与协作取消架构

### 调研结论
[LlmEngine.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/slowpath/LlmEngine.h#L41) 已引入 `mutable std::mutex m_generateMutex`，所有 `llama_context` 解码操作均受其排他保护，且 `023` 已在推理循环内接入 `const std::atomic<bool> *cancelFlag`。

### 设计选择
1. **独立接口**：在 `LlmEngine` 新增 `QString generateTeachingTip(const QString &rawDraft, const QString &englishOutput, const QString &chineseGloss, const std::atomic<bool> *cancelFlag = nullptr) const`，复用同一个模型实例、KV Cache 清理与 `m_generateMutex`（先锁前检查 `cancelFlag`、加载锁内每 token 解码前检查 `cancelFlag`），零额外内存占用（无需加载第二个 LLM）。
2. **专用状态机与生命周期隔离**：在 `SessionController` 中为教学提示维护独立于主慢流防抖的状态：
   - `TeachingTipState`：`Idle` / `Generating` / `Ready` / `Error`；
   - `m_teachingTipVisible`（bool，默认 `false`）；
   - `m_teachingTipText`（QString，含 2–3 条结构化要点；若当前为 3B 模型则由 UI 或后缀附加轻量升级建议）；
   - `m_teachingCancelFlag`（`std::shared_ptr<std::atomic<bool>>`）与 `std::uint64_t m_teachingGenerationId`（单调递增代际号）；
   - 缓存键 `m_teachingCacheKey`（由 `rawDraft + "\n" + englishOutput` 组成）：若用户按 `Alt+/` 关闭又在未修改草稿前提下再次按 `Alt+/` 打开，直接展示已有结果无需二次推理。
3. **非阻塞作废规则**：任何新击键（`submitKeystrokes` 文本或纠偏变化）、清空、回车提交（`confirmWorkbench` / IME Enter / Alt+Enter）或 `resetImeSession()` 均在 UI/主线程 `O(1)` 时间内调用 `invalidateTeachingTip()`：
   - 置位旧 `m_teachingCancelFlag->store(true)`；
   - `++m_teachingGenerationId`；
   - 清空 `m_teachingTipText`、`m_teachingCacheKey`、`m_teachingTipVisible = false`、`m_teachingTipState = TeachingTipState::Idle` 并立即 emit 信号；
   - 后台工作线程回投至主线程（`QMetaObject::invokeMethod`）时首先对比 `genId == m_teachingGenerationId && !cancelFlag->load()`，不匹配则直接丢弃。
4. **Prompt 规范与长度预算**：系统提示要求严格使用简体中文分点输出（上限约 `140–160` generated tokens），覆盖以下最多 3 个维度的有效观察（跳过不适用维度以保持精简）：
   - 【纠错原因】：指出原句英语语法/冠词/时态/拼写错误及修正理由；
   - 【混输词汇】：给出用户输入中的拼音/国罗/小鹤逃生词对应的标准英文单词或短语；
   - 【地道建议】：给出更自然表达或语序调整简要提示。

---

## 4. macOS `.nonactivatingPanel` 内 🎓 点击与轮询生命周期

### 调研结论
1. [CandidatePanel.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/CandidatePanel.swift#L18-L30) 创建了带有 `[.borderless, .nonactivatingPanel]` 掩码的 `NSPanel`。AppKit 规范下 `.nonactivatingPanel` 窗口中的 `NSButton` 接收鼠标点击会触发其 `target/action` 回调，同时**不会**激活当前输入法应用、也**不会**使宿主文本编辑器失去输入焦点或触发 `deactivateServer`。
2. 现有 [BabelInputController.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/BabelInputController.swift#L17-L63) 通过 `previewPollTimer` 每 120ms 调用一次 `ipcClient.pollPreview()`，但当前停止条件仅检查 `previewState` 是否处于 `Debouncing/Generating/Stale`。当慢流已达 `Ready` 后再点击 🎓 触发 `REQUEST_TEACHING_TIP` 时，仅 `teachingState` 处于 `Generating`。

### 设计选择
- 在 `CandidatePanel` 新增 `public var onTeachingCapClicked: (() -> Void)?` 回调，由 `BabelInputController` 在初始化或 `activateServer` 时绑定：点击 🎓 调用 `ipcClient.requestTeachingTip()` 并立即将返回结果刷新到 `CandidatePanel.shared.update(...)`，随后调用 `startOrUpdatePolling(previewState:result.previewState, teachingState:result.teachingState)`。
- `startOrUpdatePolling` 与 `handlePreviewPollTimer` 停止条件改为：`previewState` 不在 `Debouncing/Generating/Stale` **且** `teachingState != "Generating"` 时才停止定时器。
- T 字浮窗布局结构（`AppKit` 原生 `NSStackView`）：
  - 上层 `previewStackView`：第一行水平 `topHeaderRow`（`previewLabel` + 可见性由 `previewState == "Ready"` 控制的 `teachingCapButton` 🎓，且已展开时可用 accent 背景高亮状态区分），第二行 `tipLabel`（中文核对句）；
  - 横向分隔线 `separatorBox`；
  - 下层水平容器 `bottomSplitStackView`（`.horizontal`，`.top` 对齐）：
    - 左列 `candidateColumnStack`（`.vertical`，最多 5 项竖排候选 + 底部分页条 `◀ 1/3 ▶  - =`）；
    - 竖向分隔线 `verticalSeparatorBox`（仅当右下教学区展开且有左列时显示）；
    - 右列 `teachingPanelStack`（`.vertical`，默认 `isHidden = true`；仅当 `teachingVisible == true` 时展开显示标题「教学提示」、加载中/正文及 3B 低配提示，宽度约 `260–300pt`）。

---

## 5. 跨平台 `Alt+/` 按键映射与 `÷` 字符防泄漏

### 调研结论
- 在 macOS US ANSI 键盘布局下，按下 `Option + /` 时系统 `NSEvent.keyCode` 固定为 `44`（`kVK_ANSI_Slash`），而 `event.characters` 默认生成 Unicode 除号 `'÷'`（`U+00F7`）。
- [BabelInputController.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/BabelInputController.swift#L104-L120) 目前仅放行 `keyCode in [123, 124, 36, 76]`（Option+←/→/Enter），且将 `printableChars` 过滤为 `0x20..0x7E`。若 `hasMarkedText == true` 时放行 `keyCode == 44`，`printableChars` 会自动把 `'÷'` 过滤成空串 `""`，再结合 `keyCode=44` + `modifiers(.option)` 传给 C++ 后端。
- Windows 下对应虚拟键码 `VK_OEM_2`（`0xBF`）+ `MOD_ALT`（`0x01`）；Linux X11/Wayland 下对应 Keysym `XK_slash`（`0x002F`）+ `Mod1`（`1<<3`）。
- Qt QML 桌面工作台在 macOS 上按下 `Option+/` 时，`Keys.onPressed` 同样收到 `event.modifiers & Qt.AltModifier` 与 `event.key === Qt.Key_Slash`（需注意 macOS 下 `event.text` 可能为 `'÷'`，`TextEdit` 在收到未被 `Keys.onPressed` 消费的 `÷` 时虽会被 `sanitizePrintableAscii` 拦截，但**仍应在 `Keys.onPressed` 中判断 `(event.modifiers & Qt.AltModifier) && (event.key === Qt.Key_Slash || event.text === "÷" || event.text === "/")` 并置 `event.accepted = true`**，从而确保慢流未就绪时按 `Alt+/` 无任何文本扰动且不触发 `onTextChanged` 重启防抖）。

### 设计选择
- [ImeKeyEvent.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/ImeKeyEvent.h) 枚举 `ImeKey` 新增 `Slash`。
- [ImeKeyEvent.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/ImeKeyEvent.cpp) 三平台转换函数分别添加 `case 44`（macOS）、`case 0xBFu`（Windows）、`case 0x002Fu`（Linux）→ `event.key = ImeKey::Slash`。
- `SessionController::handleImeKeyEvent` 中：当 `event.key == ImeKey::Slash && hasImeModifier(event.modifiers, ImeModifier::Alt)` 时，若 `m_outputPreview.generationState == GenerationState::Ready && !m_outputPreview.content.isEmpty()` 则调用 `toggleTeachingTip()` 并返回当前 `buildImePreeditResponse()`；否则直接返回 `buildImePreeditResponse()`（`consumed = true`，no-op，不修改 `m_imeComposingText`、不打开面板）。
