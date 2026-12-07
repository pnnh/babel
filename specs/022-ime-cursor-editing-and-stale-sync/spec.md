# Feature Specification: 系统输入法句中光标编辑、跨平台按键映射与 Stale 慢流同步修复

**Feature Branch**: `022-ime-cursor-editing-and-stale-sync`

**Created**: 2026-12-07

**Status**: Draft

**Input**: User description: "1. 修复系统输入法慢流预览与英文学习提示在继续追加/修改输入进入 Stale 状态后停留在上一轮旧结果的轮询 Bug；2. 系统输入法支持句中光标移动与原地编辑：←/→ 逐字符移动、Option+←/→（Windows/Linux 对应 Alt+←/→）按词元跳转、Home/End 跳句首/句尾、Backspace 向左删字、Forward Delete（macOS Fn+Backspace/Delete 117，Windows/Linux Delete）向右删字，光标移至已有词元或修改词元时自动重弹并更新候选框，无论光标在句中还是句尾按 Enter 一律提交整句最终预览；3. 浮窗位置锚定句首（forCharacterIndex: 0）避免左右晃动；4. 在核心引擎引入平台无关按键与修饰键抽象，隔离 macOS/Windows/Linux 键码差异。"

**语言（宪章《语言与文档规范》）**：用户故事、验收场景、功能需求、成功标准等说明性文字 MUST 使用简体中文；类名、路径、协议等技术标识可保留英文。

## User Scenarios & Testing *(mandatory)*

### User Story 1 - 修复系统输入法慢流 Stale 状态停滞 Bug，与工作台结果一致 (Priority: P1)

用户在系统输入法组字过程中停顿一次等待第一轮慢流 AI 给出结果（状态变为 `Ready`）后，继续追打或修改后续词元时，系统输入法悬浮面板能够持续轮询直至新一轮慢流完成，展示与桌面工作台完全一致的最新整句译写与英文学习提示，且不触发额外的模型推理消耗。

**Why this priority**: 目前 `BabelInputController` 漏判 `"Stale"` 状态会导致悬浮窗永久停留在第一轮旧英文提示，是真实用户可见的正确性缺陷且修复链路独立清晰。

**Independent Test**: 模拟慢流进入 `Ready` 后再输入新字母使 `DebounceScheduler` 进入 `Stale` 状态，验证系统输入法轮询逻辑仍判定需要继续轮询，并在后台生成完成后拉取到最新 `previewText` 与 `learningTip` 才停止轮询。

**Acceptance Scenarios**:

1. **Given** 系统输入法已完成第一轮慢流生成（`previewState == "Ready"`）且停止了预览轮询，**When** 用户继续键入字符使后端状态变为 `"Stale"`，**Then** 客户端启动或保持预览轮询定时器，并在状态经过 `"Generating"` 再次到达 `"Ready"` 后刷新浮窗中的整句中文与英文学习提示再停止轮询。
2. **Given** 系统输入法组字期间桌面工作台与悬浮窗共享后端 `SessionController`，**When** 慢流完成同一轮生成，**Then** 仅触发一次 `LlmEngine::generate` 调用，两端最终展示完全相同的译写与学习提示文本。

---

### User Story 2 - 系统输入法支持左右键句中移动光标与原地增删改词 (Priority: P1)

用户在系统输入法输入长句（例如 `"meiyou chifan ye e wei shenme"`）发现漏字或错拼时，无需删除末尾全部已输入内容，可以直接按 `←` / `→` 移动预编辑光标到 `"ye"` 与 `"e"` 之间插入 `"bu "`，或移到既有单词上修改拼写，下方候选框随之重新弹出并更新候选，原有未改动词元的手动选词记录依然保留。

**Why this priority**: 整句输入、反复修改后再一次提交是 Babel 面向混输与非母语英文学习者的核心交互闭环。

**Independent Test**: 通过 `handleImeKeyDown` 输入多词句子并手动选定前后词元后，按 `←` 将光标移回句中插字、改字或重选候选，验证 `markedText`、`cursorPosition`（UTF-16 偏移）、重弹出的当前词 `candidates` 与未修改词元的 `manualOverride` 保留情况。

**Acceptance Scenarios**:

1. **Given** 预编辑态下已输入 `"meiyou chifan ye e"` 并对各词完成手动选词，**When** 用户多次按下 `←` 将光标移至 `"e"` 前，**Then** `cursorPosition` 指向句中对应 UTF-16 偏移且宿主 `setMarkedText` 光标同步到该位置，未改动词元已选结果保持不变。
2. **Given** 光标处于两个单词之间或某个既有词元中间，**When** 用户键入字母或空格（如插入 `"bu "`），**Then** 字符插入在光标处、光标右移，插入的新词元弹出实时候选，左右两侧未改动的已选汉字/英文保持原选择不丢失。
3. **Given** 光标回移到之前已输入且曾选过或收起过候选的词元范围内，**When** 光标跨越词边界落入该词元，**Then** 该词元下方候选框自动重新弹出并展示其候选列表；若用户紧接着修改该词元字符，候选列表实时更新。
4. **Given** 光标位于句子中间任意位置，**When** 用户按下 `Enter`，**Then** 提交整句最终预览文本（慢流 `Ready` 时提交 AI 译写，否则提交快流规整结果），而非仅提交光标前部分或截断句子。

---

### User Story 3 - 按词跳转、Home/End、Forward Delete 与跨平台按键映射抽象 (Priority: P2)

用户在长句修改时，可以使用组合键按词跳转（macOS 下为 `Option+←` / `Option+→`，Windows/Linux 下为 `Alt+←` / `Alt+→`）、`Home` / `End` 跳至句首/句尾，以及向前删除右侧字符（macOS 为 `Fn+Backspace` / 独立键盘 Forward Delete，Windows/Linux 为 `Delete` 键）；同时底层引擎通过平台无关的按键与修饰键抽象消费事件，避免平台特定键码散落进业务编辑逻辑。

**Why this priority**: 长句编辑没有跳词和前向删除时逐格按箭头效率较低；提前抽象跨平台键码也有助于后续在 Windows/Linux 复用同一套会话状态机。

**Independent Test**: 单元测试分别使用 macOS 键码映射（含 `keyCode 123/124` + `Option`、`115/119`、`117`）与抽象按键转换入口，验证跳词、句首句尾跳转、前向删除行为及 Windows/Linux 抽象映射语义。

**Acceptance Scenarios**:

1. **Given** 预编辑文本为 `"meiyou chifan ye e"` 且光标在句尾，**When** 用户按 `Option+←`（抽象为 `Alt+Left`），**Then** 光标向左跳过最近一个词元边界停在其词首；连续按 `Option+→`（`Alt+Right`）则向右按词边界逐词跳转；其他含 `Command` / `Control` 或非导航 `Option` 快捷键仍保持原“重置并透传”策略。
2. **Given** 预编辑文本非空且光标在句中，**When** 用户按 `Home` 或 `End`（包括 MacBook `Fn+←` / `Fn+→`），**Then** 光标分别跳转至 `0`（句首）或文本末尾（句尾），并据此更新锚定词元与候选框。
3. **Given** 预编辑文本为 `"ab cd"` 且光标在索引 `1`（`a` 与 `b` 之间），**When** 用户按 Forward Delete（macOS `keyCode == 117` / Windows & Linux `Delete`），**Then** 删除光标右侧的 `'b'` 变为 `"a cd"`，光标保持在索引 `1` 不变；若全句只剩 1 个字符且从两侧删空，重置预编辑会话返回空。

---

### User Story 4 - 空闲态透传、光标边界保护与浮窗稳定锚定 (Priority: P2)

在未进入组字态时按下方向键、`Option/Alt+方向键`、`Home`/`End` 或 `Forward Delete`，输入法一律不拦截；组字态下光标到头继续按左/上界键不越界、浮窗始终稳固停在句首不左右跳动。

**Why this priority**: 保护宿主应用正常的光标移动与删除体验，并确保句中编辑时悬浮窗口视觉稳定。

**Acceptance Scenarios**:

1. **Given** 输入法处于空闲态（预编辑串为空），**When** 用户按下 `←`、`→`、`Option+←`、`Option+→`、`Home`、`End` 或 `Forward Delete`，**Then** 输入法返回未消费（`consumed = false`），交由宿主应用处理。
2. **Given** 光标已位于句首 `0`（或句尾末尾），**When** 继续按 `←` / `Backspace`（或 `→` / `Forward Delete`），**Then** 光标停在合法边界内不越界，不清空已有句子且保持正常预编辑消费。
3. **Given** 处于预编辑态且光标在句中左右移动，**When** macOS 客户端刷新悬浮窗，**Then** 宿主 `setMarkedText` 的 `selectionRange` 跟随 `cursorPosition` 移动，而悬浮候选窗定位继续锚定句首字符位置（`forCharacterIndex: 0`）。

---

### Edge Cases

- **UTF-8 / UTF-16 光标偏移一致性**：内部存储 `m_imeComposingText` 为 UTF-8 `std::string`，而 Cocoa `NSRange` 与 `FastCorrector::buildLattice` 使用 UTF-16 码元下标；若预编辑缓冲中通过标点输入含中文或全角字符，必须通过 `QString` UTF-16 位置准确换算字节偏移执行插/删，禁止按字节索引直接 `erase`/`insert` 截断多字节 UTF-8 字符。
- **macOS `Option+←/→` 客户端门禁协同**：当前 `BabelInputController.swift` 第 100 行会拦截一切带 `.option` 的按键并直接发 `RESET` 透传；必须精准只对“当前处于预编辑态（`hasMarkedText`）且仅含 `.option`（不含 `.command`/`.control`）的左右箭头（`keyCode 123/124`）”取消前置重置、转交后端处理，其它任何 `Option` 组合键保持原行为不变。
- **`Shift+方向键` 与其他未支持修饰组合**：预编辑态下收到 `Shift+←/→` 等修饰组合时，不误触发选区也不崩溃（保持当前字符级或忽略选区；预编辑内文本选区不在本特性范围）。
- **IPC 响应向后兼容**：新增 `cursorPosition` 字段默认为 `-1`，当未显式携带或 `< 0` 时，客户端回退使用 `markedText` UTF-16 长度（句尾）。

## Requirements *(mandatory)*

### Functional Requirements

- **FR-001**: macOS IMKit 客户端（`BabelInputController.swift`）在判断预览轮询条件与定时器继续条件时 MUST 将 `"Stale"` 与 `"Debouncing"`、`"Generating"` 一并视为进行中状态（仅在变为 `"Ready"` 或 `"Idle"` 或结束组字时停止轮询），确保第二轮及后续慢流结果与桌面工作台完全同步。
- **FR-002**: 后端 IPC 响应结构 `KeyDownResponsePayload`（含 JSON 序列化与 Swift `KeyDownResult` 解析）MUST 新增可选整型字段 `cursorPosition`（默认 `-1`），表示当前 `markedText` 内的 UTF-16 光标偏移；客户端刷新 `setMarkedText` 时 MUST 将 `selectionRange` 设为 `(cursorPosition 合法范围, 0)`，并在更新 `CandidatePanel` 位置时继续使用 `forCharacterIndex: 0`（锚定句首）。
- **FR-003**: `SessionController` MUST 维护当前系统输入法组字会话的 UTF-16 光标位置，在初始化/清空会话时归零、末尾追加/删除同步更新，并在 `syncImeComposingPipeline()` 中将该光标位置传给 `submitKeystrokes(qBuffer, cursorPosition)`，从而支持光标移动跨越词元时自动重置 `Esc` 收起状态并重弹当前词元候选框，以及增删改词时双端保留未改动词元的 `manualOverride`。
- **FR-004**: 系统 MUST 在会话/IPC 边界提供平台无关按键抽象（逻辑键枚举涵盖 `Left`、`Right`、`Home`、`End`、`Backspace`、`ForwardDelete`、`Enter`、`Escape`、`Space`、`Tab`、`Minus`、`Equal`、`Printable` 与逻辑修饰键标志 `Shift`、`Alt`、`Control`、`Meta`），并提供 macOS 物理键码转换适配器（`123→Left`、`124→Right`、`115→Home`、`119→End`、`51→Backspace`、`117→ForwardDelete` 等，macOS `Option` 映射为 `Alt`）及 Windows/Linux 按键映射接口约定（`Delete` 映射为 `ForwardDelete`、`Alt` 映射为 `Alt`），同时保持现有 `handleImeKeyDown(keyCode, characters, modifiers)` 调用签名向后兼容。
- **FR-005**: 在预编辑态下，`SessionController` MUST 正确处理以下光标与编辑操作，且在到达文本首尾边界时安全钳位不越界、删空最后字符时重置会话：
  - `Left` / `Right`：逐 UTF-16 字符（兼容代理对/非 BMP 时按完整码点边界）左移/右移；
  - `Alt+Left` / `Alt+Right`（macOS `Option+←/→`）：按词边界（空白与 `FastCorrector::isWordBoundaryDelimiter` 标点边界）向左/向右跳至上一词元起始或下一词元结束/起始；
  - `Home` / `End`：跳转至 `0` / 预编辑文本末尾；
  - `Backspace`：删除光标左侧 1 个字符并将光标左移；在位置 `0` 时保持不变；
  - `ForwardDelete`：删除光标右侧 1 个字符且光标偏移保持不变；在文本末尾时保持不变；
  - 可打印字符、空格及标点：在当前光标偏移处插入并将光标右移；
  - `Enter`：无论光标位于句中还是句尾，均提交当前整句预览文本（`resolveCurrentImePreviewText()`）并重置会话。
- **FR-006**: macOS IMKit 客户端（`BabelInputController.swift`）MUST 放行预编辑态下的 `Option+←/→`（无 `Command`/`Control`）给后端处理；在空闲态（`hasMarkedText == false` 或后端 `m_imeComposingText` 为空）下，所有导航键、`Option+←/→`、`Home`/`End` 与 `ForwardDelete` MUST 返回 `consumed = false` 透传宿主应用。

### Out of Scope（超出显式需求边界）

以下事项未获得本轮用户授权，**MUST NOT** 在本特性中实现（宪章原则 I）：
- 不修改现有 `Option+` 其它组合键（如 `Option+Backspace` 删词、`Option+Space` 等）的透传行为。
- 不实现预编辑内的文本选区高亮（`Shift+←/→` 选区修改）或 `Command+←/→`。
- 不实现“系统输入法反过来双向写入工作台顶部 QML 文本框”。
- 本轮不直接接入尚未搭建的 Windows/Linux 系统级输入法前端（TSF / Fcitx / IBus），但 MUST 在 C++ 抽象层提供可直接映射上述平台键码与修饰键的接口与单元测试覆盖。

### Key Entities

- **ImeKey / ImeModifier / ImeKeyEvent**：平台无关输入法按键抽象模型，隔离 macOS（Cocoa `keyCode` + `Option`/`Fn+Backspace`）、Windows（VK + `Delete`/`Alt`）、Linux（Keysym + `Delete`/`Alt`）与核心会话状态机。
- **KeyDownResponsePayload**：新增 `cursorPosition`（UTF-16 偏移，默认 `-1`）的 IPC 响应实体。

## Success Criteria *(mandatory)*

### Measurable Outcomes

- **SC-001**: 系统输入法下第一轮慢流完成后继续追加输入触发 `"Stale"` 状态时，客户端 100% 继续轮询直至拿到新一轮 `"Ready"` 译写与英文学习提示，消除与工作台结果不一致现象。
- **SC-002**: 预编辑句中任意位置执行 `←`/`→`、`Option(Alt)+←/→`、`Home`/`End`、`Backspace`、`ForwardDelete` 与插入字符后，UTF-16 光标偏移准确无误、非改动词元既定手选结果 100% 保留、跨词移动后原词元候选列表正确重弹，且句中按 `Enter` 100% 提交完整整句预览。
- **SC-003**: 空闲态下上述导航与删除键 100% 返回 `consumed = false` 透传宿主应用。
- **SC-004**: 跨平台按键映射层与核心状态机通过全部新增 GoogleTest 单元测试及 CTest 全量回归（含 macOS 与抽象平台映射测试用例）。

## Assumptions

- `FastCorrector::buildLattice(rawInput, cursorPosition)` 与 `SessionController::submitKeystrokes(text, cursorPosition)` 已原生支持任意 UTF-16 句中光标位置、自动切换 `currentTokenIndex` 时解除 `m_candidatesDismissedByEsc` 并通过 `alignAndApplyManualOverrides()` 首尾对齐保留已选词元（已由源码 [FastCorrector.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.cpp#L440-L456) 与 [SessionController.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.cpp#L758-L847) 客观证实）。
- macOS IMKit 的 `BabelInputController` 已把物理键码与修饰掩码经 IPC 发往 `SessionController::handleImeKeyDown`，且对特殊功能键（如箭头、`Home`/`End`、`ForwardDelete`）已过滤私有区字符避免污染正文（已由源码 [BabelInputController.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/BabelInputController.swift#L109-L115) 客观证实）。
