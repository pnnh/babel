# 接口与交互契约：反引号引导精确拼音与非破坏性候选交互（011-backtick-pinyin-candidate-ux）

**Branch**: `011-backtick-pinyin-candidate-ux` | **Date**: 2026-12-03

**Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/011-backtick-pinyin-candidate-ux/spec.md) | **Data Model**: [data-model.md](file:///Users/Larry/Projects/pnnh/babel/specs/011-backtick-pinyin-candidate-ux/data-model.md)

## 一、`SessionController` 新增与变更的 QML 契约

### 1.1 只读属性（新增）

| 属性名 | 类型 | NOTIFY 信号 | 语义说明 |
|--------|------|-------------|----------|
| `debugPreviewText` | `QString` | `debugPreviewTextChanged()` | 原始输入按词叠加手动纠偏后的文本；无输入时为空串（主窗口调试预览栏据此展示占位提示） |
| `currentCandidatePage` | `int` | `currentCandidatesChanged()` | 当前页码（0-based） |
| `totalCandidatePages` | `int` | `currentCandidatesChanged()` | 总页数（每页 9 条；无候选时为 `0`） |
| `hasPreviousCandidatePage` | `bool` | `currentCandidatesChanged()` | 是否存在上一页（`currentCandidatePage > 0`），控制左侧小三角箭头显示 |
| `hasNextCandidatePage` | `bool` | `currentCandidatesChanged()` | 是否存在下一页（`currentCandidatePage + 1 < totalCandidatePages`），控制右侧小三角箭头显示 |

### 1.2 可调用槽方法（新增与语义变更）

| 方法签名 | 契约说明 |
|----------|----------|
| `Q_INVOKABLE void previousCandidatePage()` | 若存在上一页则 `currentCandidatePage - 1` 并发射 `currentCandidatesChanged()`（同步刷新 `imeCompositionChanged()`） |
| `Q_INVOKABLE void nextCandidatePage()` | 若存在下一页则 `currentCandidatePage + 1` 并发射 `currentCandidatesChanged()`（同步刷新 `imeCompositionChanged()`） |
| `Q_INVOKABLE void dismissCandidates()` | 若当前候选非空则将当前交互的候选栏置空隐藏（`m_candidatesDismissedByEsc = true`），不改变原始输入、调试预览或已有手动纠偏，发射 `currentCandidatesChanged()` 与 `imeCompositionChanged()` |
| `Q_INVOKABLE void selectCandidate(int number)` (**变更**) | 选择当前页第 `number`（1–9）项候选；**MUST NOT 修改原始输入框内容**（不再发射替换输入框原文的 `candidateReplacementReady`）；仅写入当前词位的手动纠偏数组并刷新 `debugPreviewText`、`rawInputSlotText`、当前候选及慢流防抖任务 |

### 1.3 既有属性保持与对齐

- `currentCandidates`（`QVariantList`）：返回**当前页**最多 9 项 `{ "number": 1..9, "text": "..." }`；当无有效候选或被 `Esc` 收起时返回空列表 `[]`。
- 英文词触发：`m_commonEnglishWords` 前缀或精确匹配命中且词位未带 `` ` `` 时，提供英文补全候选；带 `` ` `` 时提供精确全拼 / 连打多音节中文候选。
- 当某词仅有 1 条完全相等的原词透传候选（例如用户已完整输入英文且词表中无其他前缀词）或无命中时，候选列表可为空或按单英文原词提示；具体规则保证未加 `` ` `` 绝不出汉字候选。

---

## 二、键盘事件与 UI 约束契约（主窗口 & 全局浮窗）

### 2.1 按键分发优先级

在 [Main.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/Main.qml) 的 `workbenchInput` 与 [FloatingWindow.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/FloatingWindow.qml) 的 `rawInput` 中按以下优先级处理按键：

1. **禁止粘贴**：拦截所有 `StandardKey.Paste`（如 `Cmd+V` / `Ctrl+V`）与鼠标右键粘贴动作（置 `event.accepted = true` 且不写入文本框）。
2. **`Enter` / `Return`**：确认提交（主窗口执行 `confirmWorkbench()` 并清空；浮窗执行 `confirm()`）。
3. **两段式 `Esc`**：
   - 若 `SessionController.currentCandidates.length > 0`：调用 `SessionController.dismissCandidates()`，置 `event.accepted = true`（不清空文本，不关闭浮窗）；
   - 否则：主窗口清空 `workbenchInput` 并提交空草稿；浮窗调用 `SessionController.cancel()`。
4. **候选栏非空时的选词与翻页**（仅当 `event.modifiers === Qt.NoModifier` 且 `SessionController.currentCandidates.length > 0`）：
   - `Qt.Key_1`..`Qt.Key_9`：若 `num <= currentCandidates.length`，调用 `selectCandidate(num)` 并置 `event.accepted = true`；否则允许按需处理或输入（建议仅在有对应编号时截获，无对应编号或 `0` 允许输入数字或统一在 `Esc` 后输入，具体按 `num <= length` 执行）；
   - `Qt.Key_Minus`（`-`）：若 `SessionController.hasPreviousCandidatePage`，调用 `previousCandidatePage()`，并置 `event.accepted = true`（在候选栏展开多页或非空时阻止误输入，按需求“候选栏不为空时触发候选/翻页，为空时允许输入”：候选栏非空时按 `-`/`=` 一律执行对应翻页并消费事件不入输入框）；
   - `Qt.Key_Equal`（`=`）：同理，候选栏非空时调用 `nextCandidatePage()` 并消费事件。
5. **纯 ASCII 字符输入约束**：
   - 输入框声明 `inputMethodHints: Qt.ImhLatinOnly`；
   - 在文本变更事件中仅保留可打印 ASCII（`0x20`–`0x7E`；若出现中文、全角符号、换行控制符或通过输入法强行注入的非 ASCII 字符，立即过滤移除并保持光标有效）。

### 2.2 工作台 vs 浮窗 UI 差异契约

| 界面要素 | 主窗口混合输入测试台 | 全局浮动窗口 | macOS IMKit 候选面板 |
|----------|----------------------|--------------|----------------------|
| 候选栏是否常驻 | **始终显示**（无候选时显示提示文案“输入英文或以 `` ` `` 引导拼音触发候选…”） | 有候选时显示 | 有候选或预览时显示 |
| 调试预览栏 | **始终显示**，位于候选栏与“快流整句规整化预览”之间（无内容显示占位提示） | **不显示** | **不显示** |
| 翻页箭头指示 | 左右小三角（`◀` / `▶`），按 `hasPreviousCandidatePage` / `hasNextCandidatePage` 独立显隐，支持点击 | 左右小三角（`◀` / `▶`），支持点击 | 左右小三角（`◀` / `▶`）指示（`CandidatePanel.swift`） |
| 禁中文 & 禁粘贴 | 启用 | 启用 | 不适用（输入法自身接管目标应用按键） |

---

## 三、macOS IMKit IPC 与核心状态契约

### 3.1 IPC 协议兼容性

继续完全复用现有 `KeyDownResponsePayload` JSON 结构（见 [UnixDomainSocketServer.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/ipc/UnixDomainSocketServer.cpp) 与 [IpcClient.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/IpcClient.swift)），**无需新增或破坏 IPC 字段**：
- `markedText`：保留原始纯 ASCII 组合串（含 `` ` `` 引导符）；
- `previewText` / `previewState` / `learningTip`：反映手动纠偏后的快流/慢流预览；
- `candidates` / `pageIndex` / `totalPages`：直接映射 `SessionController` 当前页切片及总页数。

### 3.2 `SessionController::handleImeKeyDown()` 行为契约

1. **起始触发条件**：`m_imeComposingText` 为空时，仅当无 `Control/Option/Command` 修饰键且输入单个 ASCII 字母（`A`–`Z`/`a`–`z`）或反引号 `` ` `` 时，进入整句组字会话；其余按键保持透传（`consumed = false, action = "NONE"`）。
2. **Backspace**：直接删除 `m_imeComposingText` 末尾字符并重新执行 `syncImeComposingPipeline()`（由词数组首尾对齐算法自动清除受影响词位的手动纠偏，无需维护单独的 `m_imeHistoryStack` 字符替换快照）。
3. **两段式 `Esc`**：候选非空时调用 `dismissCandidates()` 返回当前预编辑与空候选；候选已为空时执行 `resetImeSession()` 取消组字并隐藏面板。
4. **选词与翻页**：非空候选中按下 `1`–`9` 调用 `selectCandidate()` 进行非破坏性纠偏并回传刷新；按下 `-`（`keyCode == 27`）/ `=`（`keyCode == 24`）调用 `previousCandidatePage()` / `nextCandidatePage()` 并回传刷新；候选为空时允许将数字与 `-`/`=` 作为正文追加至 `m_imeComposingText`。
5. **Space / Enter / 标点**：均与既定方案 A 一致，`Enter` 优先提交 `outputPreview`（若已就绪）否则提交纠偏后的快流规整结果，随后清空完整会话与纠偏数组。
