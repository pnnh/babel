# Feature Specification: 桌面工作台设置页分离、系统输入法 T 字布局与按需教学提示面板

**Feature Branch**: `024-ui-redesign-and-teaching-panel`

**Created**: 2026-12-07

**Status**: Draft

**Input**: 第二期 UI 重构与按需教学提示功能（紧接 `023-english-primary-slowpath`）：
1. 调试主窗口将右侧模型设置面板移入右上角齿轮图标触发的内置独立设置页（带返回按钮），原右侧区域改造为按需「教学提示」区；
2. 慢流结果就绪后在结果旁展示博士帽图标（🎓），点击 🎓 或按 `Alt+/`（macOS `Option+/`）展开/触发教学提示生成，再按 `Alt+/` 关闭，慢流未就绪时快捷键无效；新输入/提交/重置立即中止并丢弃未完成提示，不阻塞主输入流；
3. 系统输入法浮窗改造为 T 字布局：上半部分保持英文主输出+中文核对并新增 🎓 按钮；下半部分拆分为左栏竖排候选（每页 5 项）与右栏按需教学提示（默认收起，触发后右向展开）。

**语言（宪章《语言与文档规范》）**：用户故事、验收场景、功能需求、成功标准等说明性文字 MUST 使用简体中文；类名、路径、协议等技术标识可保留英文。

## User Scenarios & Testing *(mandatory)*

### User Story 1 - 调试主窗口设置页内置切换与按需教学提示区 (Priority: P1)

作为在 Babel 桌面工作台练习英文写作的用户，我希望右上角有一个齿轮设置图标，点击后在当前主窗口内切换进入独立的模型/方案设置页（带「返回」按钮）；同时主界面的右侧区域不再常驻模型设置，而是作为按需「教学提示」区默认收起/待命。仅当慢流输出稳定就绪（`Ready`）并显示博士帽图标（🎓）后，我可通过点击 🎓 或按 `Alt+/` 展开右侧教学提示区获取针对当前句子的语法纠错、拼音逃生词与表达建议，再次按 `Alt+/` 关闭；如果我继续打字或按回车提交，未加载完的教学提示应立即中止丢弃，完全不影响主输入流畅度。

**Why this priority**: 调试主窗口是当前英文输出练习与内部联调的直接界面；将设置移出常驻主视线并替换为按需教学提示，能立刻验证双流解耦与教育辅助闭环，是整个二期改版的核心载体。

**Independent Test**: 启动工作台并输入含语法错误或拼音混杂的英文句子，待慢流就绪后验证 🎓 显示、点击 🎓 或按 `Alt+/` 展开右侧教学提示、再按 `Alt+/` 关闭、慢流未就绪时 `Alt+/` 无效、继续输入或提交后教学推理立即取消、点击右上角 ⚙️ 切换内置设置页并返回不丢失原输入状态。

**Acceptance Scenarios**:

1. **Given** 调试主窗口处于默认主视图，**When** 用户查看主窗口布局，**Then** 右上角显示齿轮设置图标（⚙️），原右侧模型/词库设置面板不再常驻于主视图，输入测试台与慢流预览占据主要空间，右侧教学提示区默认收起隐藏。
2. **Given** 用户点击主窗口右上角 ⚙️ 图标，**When** 界面切换至内置设置页，**Then** 同一主窗口内完整呈现 `SettingsPanel` 及顶部「返回」按钮（非独立弹窗）；点击「返回」后回到主视图，且原输入框草稿、选词状态与慢流预览结果完整保留。
3. **Given** 用户正在输入且慢流处于 `Idle`、`Debouncing`、`Generating` 或 `Stale` 状态（🎓 尚未出现），**When** 用户按下 `Alt+/`（macOS `Option+/`），**Then** 快捷键无效（no-op），右侧教学提示区保持隐藏，不触发任何教学推理，也不向输入框插入 `÷` 或 `/` 字符。
4. **Given** 慢流输出达到 `Ready` 且结果旁出现 🎓 图标，**When** 用户点击 🎓 或按下 `Alt+/`，**Then** 右侧教学提示区展开并显示「教学提示生成中…」占位，后台异步请求 `LlmEngine::generateTeachingTip(...)` 完成后展示 2–3 类结构化中文教学解释；再次按下 `Alt+/`（或点击关闭/🎓）时教学提示区收起关闭（保留已生成的缓存结果直至草稿变更）。
5. **Given** 教学提示区正处于 `Generating` 状态（或已展示结果），**When** 用户继续键入字符、移动光标纠偏、按 `Esc` 清空、或按 `Enter` / `Alt+Enter` 提交，**Then** 后台教学推理通过协作取消标志立即中止并丢弃过期输出，教学提示区重置回默认隐藏与 `Idle` 状态，主输入与提交零阻塞。

---

### User Story 2 - 系统输入法 T 字浮窗、竖排 5 项候选与按需教学右栏 (Priority: P1)

作为在第三方宿主应用（如编辑器、浏览器、笔记软件）中使用 Babel 系统输入法的用户，我希望候选浮窗保持上半部分“英文主输出 + 中文核对”的同时，在慢流 `Ready` 时于结果旁显示可点击的 🎓 按钮；下半部分改造为清晰的「T 字布局（一行两列）」，左下栏以竖排方式展示当前页最多 5 项候选词（方便纵览中英混排词义），右下栏为按需教学提示区——常规快速打字时右下栏保持收起以维持浮窗紧凑，当我点击 🎓 或在慢流就绪时按 `Option+/` 才向右展开下右栏显示教学解释，再按 `Option+/` 收起。

**Why this priority**: 系统输入法浮窗直接决定日常跨应用输入的视觉负担与空间占用。竖排 5 项候选配合按需展开的右下教学栏，能够在保持常规输入轻量紧凑的同时提供完整按需学习体验。

**Independent Test**: 在任意宿主输入框激活 Babel 输入法并输入混杂草稿，验证常规输入态下候选列表为左下竖排且单页上限 5 项（`1–5` 选词、`-/=` 翻页）、右侧教学栏收起；待慢流 `Ready` 后点击 🎓（不抢占宿主焦点）或按 `Option+/`，验证浮窗横向扩展呈 T 字形展示右下教学内容，再按 `Option+/` 收起；在 `Idle` 非预编辑态按 `Option+/` 验证事件透传宿主应用。

**Acceptance Scenarios**:

1. **Given** 系统输入法处于预编辑态且当前词元命中超过 5 个候选词，**When** 展示系统输入法浮窗，**Then** 候选框在下半部分左栏呈竖排排列，每页最多显示 5 项（编号 `1`–`5`）及页码指示，`1`–`5`、`Tab`、`-`/`=` 选词与翻页行为正确，超出第 5 项的旧横排数字 `6`–`9` 不再存在于单页内。
2. **Given** 系统输入法处于预编辑态且教学提示面板处于关闭状态，**When** 用户打字或翻页，**Then** 下半部分仅显示左下竖排候选（或零命中中性提醒），右下教学提示栏保持隐藏，浮窗宽度维持紧凑，不被教学区撑大。
3. **Given** 系统输入法慢流达到 `Ready` 且上栏显示 🎓 按钮，**When** 用户在 `.nonactivatingPanel` 内直接鼠标点击 🎓 按钮（或在预编辑态按 `Option+/`），**Then** 浮窗不抢占宿主焦点、不触发 `deactivateServer`，通过 IPC `REQUEST_TEACHING_TIP` 触发服务端按需生成并展开左下候选 + 右下教学提示的 T 字双栏，120ms 轮询自动刷新生成中与最终教学正文。
4. **Given** 系统输入法 T 字教学提示栏已展开，**When** 用户再次按 `Option+/`（或点击 🎓），**Then** 右下教学提示栏立即收起恢复紧凑浮窗；当用户在预编辑态且慢流未达到 `Ready` 时按 `Option+/`，**Then** 该按键被消费为无操作（不产生 `÷`、不终止预编辑、不展开空教学栏）；当输入法处于非预编辑态（`Idle`）按 `Option+/` 时，**Then** 按键直接透传给宿主应用。

---

### User Story 3 - 全档位教学提示引擎与跨平台 Alt+/ 按键抽象 (Priority: P2)

作为开发者与多平台目标使用者，我希望教学提示生成逻辑作为独立按需能力封装在 `LlmEngine` 中，所有模型档位（3B / 7B / 14B）都允许按需调用 🎓 生成精炼的 2–3 类中文教学解释（纠错原因、拼音/国罗/小鹤转英文映射、表达优化建议），并在 3B 低配档位提供清晰提示引导；同时通过平台无关的 `ImeKey::Slash + ImeModifier::Alt` 抽象统一覆盖 macOS（`keyCode == 44`）、Windows（`VK_OEM_2`）与 Linux（`XK_slash`），避免因系统字符映射差异（如 macOS `Option+/` 输出 `÷`）导致快捷键失效或污染预编辑文本。

**Why this priority**: 将推理能力与平台无关键码抽象固化在核心层与单元测试中，既保证了 Windows/Linux 端口就绪性，也能通过确定性测试验证并发取消、防过期覆盖及跨平台键码转换。

**Independent Test**: 通过 C++ 单元测试分别覆盖 `LlmEngine::generateTeachingTip`（模型缺失/取消标志早退/与 `generate` 互斥锁协同）、`SessionController` 教学状态机（未就绪按 `Alt+/` 无效、就绪切换开关、新输入作废版本号与取消、3B 提示语）、`ImeKeyEvent` 三平台 `Alt+/` 转换，以及 IPC `REQUEST_TEACHING_TIP` 与 `teachingTip`/`teachingState`/`teachingVisible` 序列化往返测试。

**Acceptance Scenarios**:

1. **Given** `SessionController` 当前加载了 3B、7B 或 14B 任一可用本地模型且慢流处于 `Ready`，**When** 触发 `toggleTeachingTip()`，**Then** 全部三档模型均允许生成并展示教学提示；若当前模型为 3B 低配档位，教学区额外显示轻量提示「当前为 3B 轻量模型，切换 7B/14B 模型可获得更佳教学解析」。
2. **Given** `LlmEngine::generateTeachingTip` 正在后台线程执行或排队等待 `m_generateMutex`，**When** 外部取消令牌 `cancelFlag` 被置为 `true` 或请求版本号过期，**Then** 推理尽早协作退出且最终结果被丢弃，绝不覆写后续新会话的状态。
3. **Given** 平台键码转换函数分别收到 macOS `keyCode=44, chars="÷", mod=.option`、Windows `vk=0xBF (VK_OEM_2), mod=MOD_ALT` 与 Linux `keysym=0x002F (XK_slash), mod=Mod1`，**When** 调用对应 `translate*KeyEvent`，**Then** 三者均返回 `ImeKey::Slash` 且包含 `ImeModifier::Alt` 标志。

---

### Edge Cases

- **教学生成期间再次切换开关**：若用户在 `teachingState == "Generating"` 时按 `Alt+/` 关闭面板，UI 立即隐藏教学区且通过 `cancelFlag` 中止本次推理；若在结果返回前再次展开且输入草稿未变化，可重新触发或继续生成，但绝不能显示上一轮被取消的残留错位结果。
- **同草稿重复打开与关闭**：当当前草稿的慢流 `Ready` 结果及 `teachingTipText` 已生成且草稿未变时，用户按 `Alt+/` 关闭后再次按 `Alt+/` 展开，可直接复用已缓存结果，避免重复消耗推理算力；一旦草稿变更、纠偏选词或提交，必须清空该缓存。
- **候选页大小由 9 改为 5 的边界行为**：单页容量变为 5 后，原按页 `1–9` 选词收敛为 `1–5`（在工作台与系统输入法中按 `6`–`9` 不触发选词；未消费的 `6`–`9` 按现有输入法规则视为普通字符或非有效候选编号），且总页数计算 `(N + 4) / 5` 与 `-/=` 翻页及末尾高亮保持一致。
- **极短草稿或纯正确英文句子**：当用户输入的句子已完全自然正确且无拼音逃生词时，教学提示聚焦「表达地道确认与可选更自然替代表达（如有）」，避免模型强行编造不存在的语法错误。
- **模型不可用（NoModel）场景**：当本地模型未加载时，慢流无法进入 `Ready`（永远不展示 🎓），按 `Alt+/` 保持无效，系统不崩溃。
- **macOS `Option+/` 产生 `÷`（U+00F7）字符**：当处于预编辑态按 `Option+/` 时，`BabelInputController` 必须按物理键码 `keyCode == 44` 放行给后端处理，且 `rawChars` 中的非 ASCII 字符 `÷` 经清洗后不会进入预编辑文本；处于非预编辑态按 `Option+/` 时不拦截，继续让系统原样输出 `÷` 或宿主快捷键。
- **在 `.nonactivatingPanel` 中点击 🎓**：按钮交互时面板不能激活成 Key Window 抢走宿主光标；若此时恰好通过 IPC 触发教学生成，但用户立刻切换应用触发 `deactivateServer`，后台教学任务应被 `resetImeSession()` 中止且浮窗正常关闭。

## Requirements *(mandatory)*

### Functional Requirements

- **FR-001（主窗口内置独立设置页）**: 桌面工作台主窗口（[Main.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/Main.qml)）右上角 MUST 提供齿轮图标按钮（⚙️）；点击后 MUST 调用 `SessionController.openSettings()` 在当前主窗口内部切换展示 [SettingsPanel.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/SettingsPanel.qml)（设置 `embeddedMode: false` 以展示「返回」按钮），禁止新建独立系统弹窗。点击「返回」或触发 `SessionController.closeSettings()` 后回到主视图，且 MUST 保留既有草稿文本、候选纠偏、慢流预览与历史记录。
- **FR-002（主窗口原右侧区改为按需教学提示区）**: 桌面工作台主视图 MUST 移除常驻右侧设置面板；原右侧区域改造为按需「教学提示」区，常规输入态与慢流未展开时默认隐藏/折叠，不抢占主输入工作区视觉与布局空间。
- **FR-003（就绪态博士帽图标 🎓 展示控制）**: 桌面工作台慢流区与系统输入法浮窗上栏 MUST 仅在慢流输出状态为 `Ready` 且输出文本非空时（即 `canShowTeachingTip == true`）在慢流结果旁展示可点击的博士帽图标（🎓）；`Idle`、`Debouncing`、`Generating`、`Stale` 或模型不可用时 MUST 隐藏 🎓。
- **FR-004（`Alt+/` / 点击 🎓 开关语义与无就绪保护）**: 点击 🎓 按钮或按下 `Alt+/`（macOS `Option+/`）MUST 切换教学提示区展开/收起状态：展开时若尚未生成本轮教学提示，则触发后台异步推理；再次按 `Alt+/` 或再次点击 🎓 时收起教学提示区。若当前慢流未就绪（`canShowTeachingTip == false`），按 `Alt+/` MUST 判定为无效（不展开空面板、不触发推理、不向输入槽或预编辑串写入任何字符）。
- **FR-005（非阻塞中止与作废机制）**: 当用户在教学提示 `Generating` 或 `Ready` 态下继续键入字符、移动光标、执行选词纠偏、清空、`Enter` 提交英文、`Alt+Enter` 提交中文或 `resetImeSession()` 时，系统 MUST 立即置位教学取消标志 `cancelFlag` 并递增教学请求代际编号，关闭教学提示区、清空已过期教学文本，并丢弃旧线程返回的结果；主输入与提交过程 MUST NOT 等待教学推理完成。
- **FR-006（系统输入法 T 字布局与竖排 5 项候选）**: 系统输入法浮窗（[CandidatePanel.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/CandidatePanel.swift)）MUST 采用「上栏（英文主输出 + 中文核对 + 🎓） + 下栏两列（左下候选 + 右下教学提示）」的 T 字布局；候选列表由横排改为竖排，单页候选数量上限 `kImeCandidatePageSize` MUST 从 `9` 调整为 `5`（对应 `1–5` 选词、`Tab` 选第 1 项、`-/=` 翻页）。
- **FR-007（系统输入法教学右栏按需展开与无焦点点击）**: 系统输入法常规打字态下右下教学提示栏 MUST 保持收起（浮窗保持紧凑宽度）；点击上栏 🎓 按钮或在预编辑就绪态按 `Option+/` 时浮窗向右展开展示右下教学栏。`CandidatePanel` 中 🎓 按钮点击 MUST 在 `.nonactivatingPanel` 下直接通过回调发送 IPC 请求，不得抢占宿主应用焦点。
- **FR-008（IPC 协议扩展）**: IPC 协议（[IpcMessage.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/ipc/IpcMessage.h)、[IpcMessage.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/ipc/IpcMessage.cpp)、[UnixDomainSocketServer.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/ipc/UnixDomainSocketServer.cpp)、[IpcClient.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/IpcClient.swift)）MUST 新增教学提示切换消息类型 `REQUEST_TEACHING_TIP`（映射到 `MessageType::RequestTeachingTip`），并在 `KeyDownResponsePayload` / `KeyDownResult` 中新增 `teachingTip`（string）、`teachingState`（string: `Idle`/`Generating`/`Ready`/`Error`）与 `teachingVisible`（bool）字段；[BabelInputController.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/BabelInputController.swift) 的 120ms `POLL_PREVIEW` 轮询条件 MUST 扩展为在 `teachingState == "Generating"` 时同样持续轮询直至就绪或取消。
- **FR-009（按需教学推理引擎与全档位支持）**: [LlmEngine](file:///Users/Larry/Projects/pnnh/babel/babel/src/slowpath/LlmEngine.h) MUST 新增 `generateTeachingTip(rawDraft, englishOutput, chineseGloss, cancelFlag)` 方法，复用 `m_generateMutex` 互斥保护 llama.cpp 上下文并支持在采样与解码循环中检查 `cancelFlag`。3B / 7B / 14B 全部可用模型档位均开放 🎓 触发；识别为 3B 档位时界面附带切换 7B/14B 更佳的提示。教学内容输出精炼的 2–3 类中文教学条目（语法/拼写纠错、拼音/国罗/小鹤转英文词汇映射、表达优化建议，上限约 150 tokens）。
- **FR-010（跨平台 `Alt+/` 按键抽象）**: [ImeKeyEvent](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/ImeKeyEvent.h) MUST 新增逻辑键 `ImeKey::Slash`，三平台适配器分别映射 macOS `keyCode == 44`（`kVK_ANSI_Slash`）、Windows `virtualKey == 0xBF`（`VK_OEM_2`）与 Linux `keysym == 0x002F`（`XK_slash`），结合 `ImeModifier::Alt` 统一识别为 `Alt+/`；[BabelInputController.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/BabelInputController.swift) MUST 在 `hasMarkedText == true` 时将 `Option + keyCode 44`（无 Command/Control）纳入 `isComposingAltShortcut` 放行给后端。

### Key Entities

- **`TeachingTipState`**：教学提示运行状态枚举（`Idle`、`Generating`、`Ready`、`Error`），记录单句教学提示生命周期。
- **教学提示输出内容**：针对当前活跃草稿、慢流英文主句与中文核对句生成的多点简体中文学习解析文本（`teachingTipText`），随草稿变更/提交/重置立即失效，不跨句持久化。
- **跨平台按键事件 `ImeKeyEvent`**：新增 `ImeKey::Slash`，承载 `Alt+/` 逻辑语义以统一工作台与多平台输入法前端行为。

### Out of Scope

- **不改动快流词频与候选重排规则**：不修改 `FastCorrector`、`ContextReranker` 或 `UserLexiconStore` 的词频排序算法（仅收紧候选分页显示上限为 5 项）。
- **不引入独立设置弹窗**：不使用单独 OS `Window` 承载设置页面，完全复用单窗口视图切换。
- **不持久化教学提示历史**：教学提示仅面向当前正在编辑/确认的句子，不保存历史记录列表或导出日志。
- **不实现 Windows / Linux 原生输入法 UI 进程**：本特性仅在跨平台 `ImeKeyEvent` 适配层完善 `Alt+/` 键码映射，桌面 UI 与系统输入法界面落地范围仍为 Qt QML 工作台与 macOS IMKit 浮窗。
- **不改变慢流英文主输出、`Alt+Enter` 提交中文或 `learningTipEnabled` 既定契约**。

## Success Criteria *(mandatory)*

### Measurable Outcomes

- **SC-001（主窗口界面去噪与设置可达性）**: 桌面工作台默认主界面不再常驻设置表单；点击右上角 ⚙️ 在 1 帧/瞬时完成视图切换并显示「返回」按钮，点击「返回」后 100% 保留原有输入草稿与慢流结果。
- **SC-002（常规输入零额外延迟）**: 开启默认隐藏的教学提示功能后，用户常规打字、选词、慢流主输出与 `Enter`/`Alt+Enter` 提交流程的端到端延迟不受教学提示推理影响（正常输入期间 0 次自动教学推理；未完成教学推理在键入或提交后被协作取消，不阻塞新慢流请求超过单轮中止检查窗口）。
- **SC-003（T 字浮窗与竖排 5 项候选准确度）**: 系统输入法常规预编辑态下浮窗仅展示上栏+左下竖排 5 项候选；当慢流 `Ready` 且点击 🎓 或按 `Option+/` 时，浮窗在 1 次 `POLL_PREVIEW`（120ms）周期内响应状态变更并展开呈 T 字双栏，无抢占宿主焦点或触发 `deactivateServer` 现象。
- **SC-004（工程与测试验证）**: C++ 全量测试集（含新增的 `Alt+/` 三平台键码转换、5 项候选分页、教学状态机与协作取消、IPC `REQUEST_TEACHING_TIP` 协议与 `LlmEngine::generateTeachingTip` 测试）全部通过，且 macOS `BabelInputMethod` Swift 6 编译零错误零警告。

## Assumptions

- 现有 `SessionController` 已具备 `settingsVisible`、`openSettings()` 与 `closeSettings()` 属性与槽位，且 `SettingsPanel.qml` 已在 `embeddedMode == false` 时自带「返回」按钮与 `closeSettings()` 调用，本特性直接复用该成熟机制。
- 现有 `LlmEngine` 通过 `m_generateMutex` 与 `std::atomic<bool> *cancelFlag` 支持安全串行互斥和协作式中止；由于慢流通常仅在用户停顿后已经输出完成（`Ready`）才允许用户触发 🎓，教学提示与主慢流不会在正常操作中同时争抢模型，而用户继续输入产生的新慢流任务可通过取消教学提示 `cancelFlag` 快速获取锁。
- 候选单页容量常量 `SessionController::kImeCandidatePageSize` 目前由工作台和系统输入法共用，本特性将其统一从 `9` 调整为 `5`（用户已在第 2 题选定方案 A：每页展示 5 项），工作台提示文案与数字选词快捷键（`1–5`）同步收敛以保持跨前端体验一致。
