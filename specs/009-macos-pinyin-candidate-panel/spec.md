# Feature Specification: macOS 原生基础拼音候选与光标跟随 Panel

**Feature Branch**: `009-macos-pinyin-candidate-panel`（延续本仓库既有做法，以 `specs/009-macos-pinyin-candidate-panel/` 目录隔离）

**Created**: 2026-11-14

**Status**: Draft

**Input**: User description: "macOS 原生混合输入法 Phase 2：实现基础拼音候选与光标跟随原生 AppKit NSPanel，支持拼音音节切分、单字/词组/多音节组词多候选检索、数字键 1~9 选词、空格首选确认、- = 翻页、宿主输入框内 Marked Text 渲染与步进选词/退格编辑"

**语言（宪章《语言与文档规范》）**：用户故事、验收场景、功能需求、成功标准等说明性文字 MUST 使用简体中文；类名、路径、协议等技术标识可保留英文。

## 背景与演进定位

在 Feature 008（`008-macos-imk-stub-ipc`）中，项目已打通 macOS 原生 Swift 6 `IMKit` 输入法 Bundle（`xyz.huable.inputmethod.babel`）、系统 TIS 注册加载、`UnixDomainSocketServer` 与 `IpcClient` 低延迟 UDS IPC 链路，以及统一图标与结构化日志，实现了按键透传与初步调试连接。

本特性作为《macOS 原生混合输入法演进方案》（[macos-ime-evolution-plan.md](../../docs/plan/macos-ime-evolution-plan.md)）的 **Phase 2（Step 2）**，旨在解决“前端已连上后端但尚不能真正输入中文”的核心缺口，交付满足日常汉语拼音打字需求的完整系统级输入能力：
1. **后端词库装配与拼音多候选状态机**：修复 `babel --daemon` 未向 `UnixDomainSocketServer` 传入已加载真实词库的 `FastCorrector` 缺陷，并在快流侧补充面向连续拼音的汉语拼音音节切分与多层次精确/组词候选查询，以及支持分页、步进选词、退格/取消的状态机。
2. **原生 AppKit 光标跟随候选浮窗（`NSPanel`）**：在 Swift IMKit 前端实现无边框非激活毛玻璃 `CandidatePanel`，通过 `[client attributesForCharacterIndex:lineHeightRectangle:]` 精确跟随宿主光标（含多屏幕与屏幕边缘防溢出翻转）。
3. **宿主输入框内 Marked Text 交互**：在宿主应用光标处渲染带下划线的音节分隔预编辑文本及步进选词后的混合预编辑文本，支持数字键 `1~9` 选词、空格键确认首选、`-` / `=` 翻页、`Backspace` 回退及 `Escape` 取消。

---

## User Scenarios & Testing *(mandatory)*

### User Story 1 - 拼音音节切分、多候选检索、数字键选词、空格首选与翻页 (Priority: P1)

用户在任何文本编辑区切换至 `Babel 拼音` 输入法并启动后台守护进程后，键入单音节拼音（如 `wo`、`hao`）、词组拼音（如 `zhege`）或连续多音节拼音（如 `wojintian`），后端实时完成汉语拼音音节切分与多层次词库匹配（整词精确匹配、多音节自动组词合成首选、简拼、前缀词与首音节候选），用户可通过空格确认首选或数字键 `1~9` 选择任意候选词上屏，也可按 `-` / `=` 翻阅多页候选。

**Why this priority**: 这是日常汉语拼音输入法能够真正产出中文汉字与词组的最核心能力。

**Independent Test**: 通过单元集成测试与 TextEdit 实机打字验证：键入 `wo` 返回多候选中文列表（“我”等）；键入 `zhege` 空格上屏“这个”；键入 `wojintian` 首选组合为“我今天”；键入 `hao` 后按 `=` 翻至第 2 页再按 `-` 返回第 1 页；按 `1~9` 对应序号选中候选。

**Acceptance Scenarios**:
1. **Given** `babel --daemon` 正在运行且已装配真实词库，**When** 用户输入单个拼音音节（如 `wo` 或 `hao`），**Then** 返回多个中文候选词（如“我”、“好”及同音字），且不被英文词表拦截导致无法打出 `hao`/`hen`/`you` 等常用汉字。
2. **Given** 候选列表多于 9 项（`totalPages > 1`），**When** 用户按下 `=`（下一页）或 `-`（上一页），**Then** 候选窗切换对应页码的最多 9 条候选词，页码越界时保持边界不溢出。
3. **Given** 当前显示候选列表，**When** 用户按下空格键或数字键 `1~9` 且消耗全部未定拼音，**Then** 目标中文词通过 `[client insertText:replacementRange:]` 原子化上屏并清空组合会话。

---

### User Story 2 - 原生 AppKit `NSPanel` 候选浮窗与光标坐标跟随 (Priority: P2)

当用户输入拼音进入组合状态时，系统在当前输入光标正下方（屏幕底边空间不足时自动向上翻转）展示原生的毛玻璃圆角横向候选浮窗（显示 `1~9` 编号候选与翻页提示），且浮窗保持非激活属性（不抢夺宿主应用焦点）；当上屏完成、按下 `Esc`、触发系统快捷键或切换输入焦点时，浮窗即时隐藏。

**Why this priority**: 无候选窗则无法辨识多音字、词组编号与翻页状态，原生非激活 `NSPanel` 是 macOS 输入法标准视觉体验的载体。

**Independent Test**: 在 TextEdit、终端或浏览器多处移动光标后输入拼音，观察候选窗准确出现在光标下方且不抢占窗口焦点；将编辑窗拖至屏幕最底部后输入，观察候选窗自动翻转到光标上方而不被屏幕裁切。

**Acceptance Scenarios**:
1. **Given** 宿主应用窗口聚焦并输入 `ni`，**When** 后端返回 `UPDATE_PREEDIT` 与非空 `candidates`，**Then** 前端调用 `attributes(forCharacterIndex: 0, lineHeightRectangle:)` 获取光标矩形，在光标下方显示 `CandidatePanel` 且宿主窗口仍保持第一响应者聚焦状态。
2. **Given** 光标靠近当前屏幕下边界或右边界，**When** 展示 `CandidatePanel`，**Then** 面板依据所在 `NSScreen.visibleFrame` 自动向光标上方翻转或向左平移避让，确保全部候选文字完整可见。
3. **Given** 候选窗正在展示，**When** 触发 `COMMIT_TEXT`、按下 `Esc` 清空预编辑、按下 `Command/Control/Option` 快捷键或触发 `deactivateServer`，**Then** 候选窗立即隐藏并向守护进程发送 `RESET` 重置状态。

---

### User Story 3 - 宿主输入框内 Marked Text 渲染、步进选词与退格编辑 (Priority: P3)

用户输入连续长拼音（如 `wojintian`）时，宿主输入框光标处实时展示按音节空格分隔的下划线预编辑字符串（`wo jin tian`）；若用户选中仅消费前缀部分拼音的候选词（如第 2 项单字“我”），预编辑区立即更新为已选中文 + 剩余拼音音节（`我 jin tian`），候选窗同步刷新剩余拼音 `jintian` 的候选，直到选完最后一截后合并整句上屏；退格（`Backspace`）可逐个退回已选片段的原始拼音或删除末尾字母。

**Why this priority**: 步进选词、音节分隔高亮与可逆退格是流畅拼写长词组和纠正误击键的基础交互保障。

**Independent Test**: 输入 `wojintian` 确认下划线 preedit 为 `wo jin tian`；按数字键选择单字“我”后验证 preedit 变为 `我 jin tian`、候选列表切换为 `jintian`；按 `Backspace` 验证已选“我”退回为 `wo`，继续退格清空后不再保留残留状态；按 `Enter` 验证原始拼音/已组合内容直接上屏。

**Acceptance Scenarios**:
1. **Given** 用户键入 `wojintian`，**When** 每次击键返回 `UPDATE_PREEDIT`，**Then** 宿主应用通过 `setMarkedText` 展示单下划线音节分隔文本 `wo jin tian`（光标置于字符串 UTF-16 末尾）。
2. **Given** 处于混合预编辑态 `我 jin tian`，**When** 用户按下空格或数字键选中“今天”，**Then** 所有已选片段拼接为 `"我今天"` 上屏，预编辑清除。
3. **Given** 处于混合预编辑态 `我 jin tian`，**When** 用户按下 `Backspace`，**Then** 优先撤销最近已选片段并恢复其对应拼音到待输入串头部，直至拼音清空退出组合态。

---

### Edge Cases

- **合法英文常用词与拼音冲突**：`FastCorrector::correct()` / `buildLattice()` 继续保留英文词表拦截（供 Standalone 与后续 Phase 3 慢流混输使用），但 `FastCorrector::queryImePinyin()` 在普通拼音输入法模式下不经英文词表短路，确保 `hen`、`hao`、`you`、`wan`、`tian` 等常见高频拼音音节都能正常候选中文。
- **组合态中的非选词按键与系统快捷键**：非组合态下仅小写英文字母 `a~z` 激活组合态，空格、数字、标点、回车、退格与大写字母均透传（`consumed = false`）；组合态下按下 `Command`/`Control`/`Option` 修饰组合键（如 `Cmd+C`、`Cmd+A`）时自动清空当前组合、隐藏候选窗并透传快捷键；组合态下按超出本页数量的无效数字键（如仅 3 项候选时按 `9`）仍消费按键但不产生误上屏。
- **单字母或生僻串兜底**：当输入尚无词条匹配的拼音串（如单字母无精确字或拼写有误）时，提供安全兜底候选或允许用户按 `Enter` 直接上屏原始输入字母串，绝不卡死组合状态。

---

## Requirements *(mandatory)*

### Functional Requirements

- **FR-001**: `babel --daemon` 启动 `UnixDomainSocketServer` 时 MUST 传入 `SessionController` 已加载的 `FastCorrector` 实例（`std::shared_ptr`），不得传空指针导致词库失效。
- **FR-002**: `PinyinTrie` MUST 新增 `queryExactFullPinyin()` 接口，支持 `maxOverreach = 0` 的精确全拼检索，按词频权重降序返回最多 `N` 条候选，且不得破坏既有 `queryByFullPinyin()` 与 `queryByAbbrev()` 的行为。
- **FR-003**: `FastCorrector` MUST 新增 `queryImePinyin()` 接口，提供现代汉语拼音合法音节正向最大匹配切分（支持 `'` 显式分隔符），并按“整串精确全拼 → 多音节自动组词合成首选 → 整串简拼 → 多音节前缀词精确匹配 → 首音节候选（含单字全拼/前缀/简拼及必要时编辑距离兜底）”层次合并去重返回带 `matchedLength` 的候选集。
- **FR-004**: `IpcMessage::KeyDownResponsePayload` MUST 新增 `candidates`（当前页最多 9 项候选字符串列表）、`pageIndex`（0 起始页码）与 `totalPages`（总页数）字段，保持序列化与反序列化完整兼容。
- **FR-005**: `UnixDomainSocketServer` MUST 维护每会话的拼音组合与步进选词状态机，支持 `a~z`/`A~Z`/`'` 输入、空格首选确认、数字键 `1~9` 选词、`-`/`=` 翻页（每页 9 项）、`Backspace` 回退已选片段或删字、`Enter` 原样上屏、`Escape` 取消清空以及修饰键透传重置。
- **FR-006**: `UnixDomainSocketServer` 收到 `RESET` 报文或客户端断开时 MUST 安全清理会话组合状态。
- **FR-007**: Swift 前端 `IpcClient` MUST 解析 `candidates`、`pageIndex`、`totalPages` 并实现 `sendReset()` 单向重置通知。
- **FR-008**: Swift 前端 MUST 新增原生 AppKit 非激活毛玻璃浮窗 `CandidatePanel`（继承/封装 `NSPanel`，`.borderless` + `.nonactivatingPanel` + `NSVisualEffectView`），支持横向编号 `1~9` 候选展示、首选高亮以及多页时的页码与 `- =` 提示。
- **FR-009**: `BabelInputController` 在收到 `UPDATE_PREEDIT` 时 MUST 通过 `client.attributes(forCharacterIndex: 0, lineHeightRectangle:)` 获取光标绝对屏幕坐标，`CandidatePanel` MUST 贴合光标下方展示并根据 `NSScreen.visibleFrame` 自动上下翻转与左右边界防溢出。
- **FR-010**: `BabelInputController` 在 `setMarkedText` 时 MUST 使用 UTF-16 长度计算 `selectionRange`，在 `COMMIT_TEXT`、清空预编辑、`Escape`、修饰键触发及 `deactivateServer` 时 MUST 立即隐藏 `CandidatePanel`。
- **FR-011**: 系统既有的 Standalone 浮窗模式（`babel --standalone`）与 `FastCorrector::correct()`/`buildLattice()` 既有单元测试 MUST 保持 100% 向后兼容。
- **FR-012**: 本阶段新增的所有 C++ 音节切分、IPC 分页选词与步进组合逻辑 MUST 配备充分的 GoogleTest 单元测试。

---

## Success Criteria *(mandatory)*

### Measurable Outcomes

- **SC-001**: `IpcProtocolTest`、`FastCorrectorTest`、`PinyinTrieTest` 在内的 C++ 自动化单元测试 100% 编译通过且全绿无回归。
- **SC-002**: `./macos/build_and_install_imk.sh` 在 Swift 6 严格并发检查模式下零错误构建并签名 `Babel.app`。
- **SC-003**: `babel --daemon` 状态下在宿主应用输入常见汉语拼音（如 `wo`、`ni`、`hao`、`hen`、`zhege`、`wojintian`），可在光标下方看到原生毛玻璃候选窗并顺利完成单字/词组/长句选词上屏。
- **SC-004**: 长拼音步进选词与 `-`/`=` 翻页、`Backspace` 回退、`Esc` 取消及 `Cmd` 快捷键透传均符合状态机预期，无丢键、卡顿或焦点抢占现象。
- **SC-005**: 运行 `./build/macos/bin/Babel --standalone` 现有桌面浮窗模式功能完好无退化。

---

## Assumptions

- 随包分发的 `rime-ice` 词典文件（`base.dict.yaml`、`ext.dict.yaml`、`8105.dict.yaml`）已在 `SessionController::bootstrapPlatformDefaults()` 时被部署和索引到 SQLite。
- 本阶段专注常规基础汉语拼音（单字、词组、连续音节组词与步进选词）与原生候选 Panel；中英混杂慢流 AI 整句 Ghost Text 预览与学习提示气泡留待 Phase 3（Step 3）实现。

