# Feature Specification: Tab 候选首项确认与移除分隔符隐式直出

**Feature Branch**: `021-tab-candidate-selection`

**Created**: 2026-12-07

**Status**: Draft

**Input**: User description: "1. 彻底移除所有空格和标点触发的隐式自动直出逻辑（包括国罗+形码辅助和小鹤音形在特定条件下的无歧义自动直出以及对应配置项），使空格始终仅表示输出空格与词元分隔；2. 在现有交互基础上新增 Tab 键选中当前页第 1 个候选（严格等同于按数字 1，统一适用于全拼、国罗、小鹤及英文候选，不自动追加空格）；3. 边界行为：空闲态（无预编辑）按 Tab 透传宿主应用；预编辑态且候选栏可见时按 Tab 选中当前页第 1 候选（含 QML 工作台不切走焦点）；预编辑态且候选栏隐藏或无候选时按 Tab 消费按键无操作；Shift+Tab 不触发选词。"

**语言（宪章《语言与文档规范》）**：用户故事、验收场景、功能需求、成功标准等说明性文字 MUST 使用简体中文；类名、路径、协议等技术标识可保留英文。

## User Scenarios & Testing *(mandatory)*

### User Story 1 - 移除全部空格与标点隐式直出，保持纯分词语义 (Priority: P1)

用户在混输中英文、输入国罗或小鹤编码、输入缩写或专有名词（如 `"IP地址"`、`"cli"`）时，敲下 `Space` 或任意分隔标点符号，系统始终仅执行分词并保留用户原始输入文本，不再根据“非英文词典且编码唯一”等隐含条件自动把输入替换成汉字，同时设置面板中不再提供“无歧义编码自动转写”开关。

**Why this priority**: 隐式分隔符直出存在不透明的触发边界（例如未收录缩写 `"ip"` 被自动转为国罗 `"依"`），移除该机制可直接消除误改写并降低用户心智负担，是本特性的首要基础改动。

**Independent Test**: 开启国罗+形码辅助或小鹤音形后，分别输入 `"ip "`、`"jey "`、`"jey,"` 与 `"IP地址"`（如 `"ip dizhi"` + 空格），验证原始词元在未显式选词前一律保持原文本，不会产生 `autoResolvedSurface` 替换，且设置界面不再显示该开关。

**Acceptance Scenarios**:

1. **Given** 已启用国语罗马字（或小鹤音形），**When** 用户输入原本在单字表中尾缀唯一的编码（如 `"jey "` 或 `"ip "`）并敲下空格，**Then** 词格保持原始字母 `"jey"` / `"ip"`，不发生汉字直出。
2. **Given** 已启用国语罗马字（或小鹤音形），**When** 用户在有效编码后直接输入分隔标点（如 `"jey,"` 或 `"jey."`），**Then** 原词元同样保持字母原样，标点不触发自动直出。
3. **Given** 用户打开设置面板，**When** 查看输入方案配置区域，**Then** 不再存在“无歧义编码自动转写”开关，开启国罗或小鹤时也不会隐式激活任何自动直出状态。

---

### User Story 2 - 按 Tab 键确认当前页第 1 个候选（等同于按数字 1） (Priority: P1)

用户在组字过程中（无论是使用全拼、国语罗马字、小鹤音形还是英文候选补全），看到候选栏第 1 项为目标词时，无需伸手去按较小的数字键 `1`，直接按 `Tab` 键即可将当前页第 1 个候选以非破坏性纠偏方式写入当前词元，效果与按数字 `1` 完全一致。

**Why this priority**: 在移除空格直出后，`Tab` 承担与主流智能提示一致的“首项补全”职责，让中英文高频首项确认更加顺手且不污染空格键的纯分词语义。

**Independent Test**: 在 IMKit 会话和 QML 工作台分别输入英文前缀（如 `"wor"`）、全拼（如 `"jint"`）、国罗和小鹤编码，验证按 `Tab` 后选中当前页第 1 候选、写入 `manualOverride` 并收起当前词候选栏，且在翻页后按 `Tab` 选中的是新页面第 1 候选。

**Acceptance Scenarios**:

1. **Given** 处于组字状态且候选栏展示多个候选（英文、全拼、国罗或小鹤），**When** 用户按下 `Tab`（无 Shift/Control/Option/Command 修饰），**Then** 系统选中当前页第 1 个候选写入当前词元并收起候选栏，且不向原始草稿末尾自动追加空格。
2. **Given** 候选栏已通过 `=` 翻至第 2 页，**When** 用户按下 `Tab`，**Then** 系统选中第 2 页的第 1 个候选（等效于当前页按 `1`），而非第 1 页第 1 个候选。
3. **Given** 用户在工作台输入框（QML 主界面）中输入内容且候选栏可见，**When** 用户按下 `Tab`，**Then** 选中当前页第 1 个候选，且输入焦点停留在文本输入框内不发生控件切换。

---

### User Story 3 - Tab 键空闲透传、无候选无操作与 Shift+Tab 保护 (Priority: P2)

当用户未处于输入组字状态（空闲态），或处于组字状态但候选栏已被 `Esc` 收起 / 当前词元无任何候选，或用户按 `Shift+Tab` 时，`Tab` 键不会误触发选词或破坏宿主应用的原本操作（如编辑器缩进、终端补全或反向切换焦点）。

**Why this priority**: 确保全局输入法拦截 `Tab` 不副作用污染桌面应用日常热键，是 `Tab` 选词可用性的必要安全边界。

**Independent Test**: 通过 IMKit `handleImeKeyDown` 和工作台键盘事件分别测试空闲态 `Tab`、已按 `Esc` 收起候选后的 `Tab`、零命中无候选词元的 `Tab` 以及 `Shift+Tab` 的响应与焦点状态。

**Acceptance Scenarios**:

1. **Given** 输入法处于空闲态（预编辑串为空），**When** 用户在任意宿主应用中按下 `Tab`，**Then** 系统返回未消费（`consumed = false`），由宿主应用处理原本的缩进或补全。
2. **Given** 处于预编辑态但候选栏已按 `Esc` 收起（或当前词元候选列表为空），**When** 用户按下 `Tab`，**Then** 系统消费该按键且不执行选词、不插入制表符、不打断当前预编辑文本。
3. **Given** 处于预编辑态且候选栏可见，**When** 用户按下 `Shift+Tab`，**Then** 不触发选第 1 候选；在 IMKit 下不改变当前选词状态，在 QML 工作台下遵循默认修饰键边界不误选词。

---

### Edge Cases

- 在 IMKit 客户端（如终端、代码编辑器）按下 `Tab` 时，即使系统 `NSEvent.characters` 为控制字符 `'\t'` 被控制字符过滤器清洗为空串，后端仍能凭借 macOS 键码（`keyCode == 48`）准确识别 `Tab`。
- 通过 `Tab` 选中第 1 候选后，当前词候选栏立即收起（与按 `1` 行为一致）；若用户继续按 `Space`，则追加空格进入下一词；若用户不按 `Space` 继续输入字母，按现有非破坏性纠偏机制重算当前词。
- 通过 `Tab` 选中候选后，若之前启用了用户词库学习与神经上下文预热，需与按 `1` 一样记录上下文共现并触发下一词元预热（因直接复用 `selectCandidate(1)`）。

## Requirements *(mandatory)*

### Functional Requirements

- **FR-001**: 系统 MUST 彻底移除所有基于空格或分隔标点触发的隐式自动直出逻辑（包括国语罗马字、小鹤音形在分隔符结束后的无歧义自动直出），空格键在任何情况下 MUST 仅代表追加空格/词元分隔，标点键 MUST 仅代表输入标点，不得隐式替换为汉字或英文词。
- **FR-002**: 系统 MUST 移除 `FastCorrectorOptions::autoResolveUnambiguous`、`PinyinLatticeCell::autoResolvedSurface`、`SessionController::autoResolveUnambiguousEnabled`（含历史配置读写与开启国罗/小鹤时自动开启的联动逻辑）以及设置面板（`SettingsPanel.qml`）中对应的“无歧义编码自动转写”UI 开关。
- **FR-003**: 在 IMKit 输入会话（`SessionController::handleImeKeyDown`）中，当预编辑文本非空、候选栏存在有效候选（`activeCandidateCell() != nullptr`）、且接收到 `Tab` 键（macOS `keyCode == 48`）且未按下 Shift 修饰键（及 Control/Option/Command）时，系统 MUST 调用等同于数字 `1` 的选词逻辑（`selectCandidate(1)`）选中当前页第 1 个候选并消费该按键。
- **FR-004**: 在 QML 主工作台输入框中，当候选栏非空（`SessionController.currentCandidates.length > 0`）且收到无修饰键的 `Qt.Key_Tab` 时，系统 MUST 拦截该按键（阻止焦点离开输入框）并调用 `SessionController.selectCandidate(1)`。
- **FR-005**: `Tab` 选词 MUST 严格复用非破坏性纠偏流程，统一适用于英文前缀/精确候选、全拼、国语罗马字及小鹤音形候选，且 MUST NOT 在原始输入草稿末尾自动追加空格。
- **FR-006**: 当 IMKit 处于空闲态（预编辑文本为空）时，按下 `Tab` 键 MUST 返回未消费（`consumed = false`）并透传给宿主应用。
- **FR-007**: 当处于预编辑态但候选栏已隐藏或当前词元无候选（`activeCandidateCell() == nullptr`）时，IMKit 侧收到 `Tab` 键 MUST 消费按键且不执行任何选词或插字操作；收到 `Shift+Tab` 时 MUST NOT 触发选第 1 候选。

### Out of Scope（超出显式需求边界）

以下事项未获得本轮用户授权，**MUST NOT** 在本特性中实现（宪章原则 I）：
- 不实现“空格键选中第 1 个候选”。
- 不在按 `Tab` 或 `1–9` 选词后自动往草稿中追加空格或自动进入下一词。
- 不新增“大写字母/特定英文缩写豁免中文匹配”的特殊规则（移除自动直出后已自然保持原文，候选列表排序策略维持现状）。
- 不新增“可选切换 Space/Tab 确认首项”的配置开关。
- 不修改 QML 非编辑区全局焦点导航行为以外的无关快捷键或候选栏视觉样式。

### Key Entities

- **PinyinLatticeCell**：统一候选格位实体，移除 `autoResolvedSurface` 字段后，`effectiveSurface()` 仅由 `manualOverride`（用户显式按 `Tab` 或 `1–9` 选中）与 `originalToken`（原始击键词元）二者决定。
- **FastCorrectorOptions**：快流候选生成策略选项，移除 `autoResolveUnambiguous` 字段，保留 `enableEnglishCandidates`、`maxPrefixOverreach`、`enablePinyin`、`enableXiaohe`、`enableGwoyeuRadicals`。

## Success Criteria *(mandatory)*

### Measurable Outcomes

- **SC-001**: 在国罗、小鹤、全拼及英文任意开启组合下，对包含空格与分隔标点的多词输入执行快流构建与预览，未发生 `Tab`/`1–9` 手动选词的词元 100% 保持原始输入文本（如 `"ip dizhi"` 保持 `"ip dizhi"`，`"jey,"` 保持 `"jey,"`）。
- **SC-002**: 候选栏展示有效候选时，按下 `Tab` 与按下 `1` 在当前词选定结果、预览文本更新、候选栏收起状态、翻页后首项对应关系及用户词库记录上 100% 等价。
- **SC-003**: 空闲态按下 `Tab` 时 100% 返回 `consumed = false` 透传宿主；预编辑无候选态按下 `Tab` 时 100% 不改写输入草稿；`Shift+Tab` 在预编辑有候选态下 0 次误触发选词。
- **SC-004**: 全部受影响单元与集成测试更新并通过 CTest 全量回归，无残留的 `autoResolveUnambiguous` / `autoResolvedSurface` 代码引用。

## Assumptions

- 现有 `BabelInputController.swift` 的 `handle(_:client:)` 已将物理键码 `keyCode`（`Tab` 为 `48`）与完整 `NSEvent.modifierFlags.rawValue`（其中 Shift 掩码位为 `1 << 17 = 0x20000`）经由 IPC 传递至 `SessionController::handleImeKeyDown`（已由源码 `BabelInputController.swift` L109-L119 与 `SessionController.cpp` L1293-L1321 客观证实）。
- 现有 `selectCandidate(1)` 已封装当前页偏移计算（`safePage * kImeCandidatePageSize + 0`）、用户词库记录、神经上下文预热与选词后收起候选栏行为（已由源码 `SessionController.cpp` L996-L1031 客观证实）。
