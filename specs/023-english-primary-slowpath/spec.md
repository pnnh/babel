# Feature Specification: 英文主输出、中文次核对与慢流协作式取消

**Feature Branch**: `023-english-primary-slowpath`

**Created**: 2026-12-07

**Status**: Draft

**Input**: User description: "两期重构的第一期：1. 调整 AI 慢流定位，将默认主输出改为完整、自然且已纠错的地道英文整句（修复英文漏主句/只出局部短语问题，覆盖纯英文纠错、中英混杂、纯中文/拼音意图识别），简短中文句子改为次要核对提示文本，全模型档位（3B/7B/14B）均可显示中文核对提示；2. 默认 Enter 提交英文结果，新增 Alt+Enter（macOS 为 Option+Enter）提交中文核对结果，AI 未就绪/模型不可用时两者均安全回退快流规整结果；3. 为 LlmEngine 与 SessionController 引入慢流推理协作式取消令牌与会话版本号防护，新输入、提交或重置会话时立即中断旧推理并丢弃过期结果。"

**语言（宪章《语言与文档规范》）**：用户故事、验收场景、功能需求、成功标准等说明性文字 MUST 使用简体中文；类名、路径、协议等技术标识可保留英文。

## User Scenarios & Testing *(mandatory)*

### User Story 1 - 慢流 AI 主输出完整地道英文整句，全档位支持中文语义核对 (Priority: P1)

用户输入纯英文草稿（含拼写或语法错误，如 `"I want to develop an system level Input Method Project."`）、中英混杂句子（如 `"wo today bu xiang work"`）或借助拼音/国罗/小鹤输入的中文生词整句时，本地慢流模型首先输出一条**完整、自然且已纠错的地道英文整句**作为主要预览与待提交文本，并在开启“中文核对提示”开关时于全部模型档位（Low 3B / Medium 7B / High 14B）下同步附带简短简体中文核对句，方便用户一眼确认英文输出是否忠实于原意。

**Why this priority**: 将 Babel 彻底回归“面向中文用户的地道英语输出练习助手”定位，解决此前模型主输出中文、英文提示偶尔丢掉主语/谓语或变成局部短语的根本问题。

**Independent Test**: 在 `LlmEngine` 与 `SessionController` 下验证提示词拆分、分隔符 `<<<ZH_GLOSS>>>` 解析、Low/Medium/High 全档位均支持启用次要中文核对提示，以及真实 3B/7B 模型面对英文错句、中英混杂和中文拼音句均能输出完整英文整句（含主谓宾完整，不退化为短语）。

**Acceptance Scenarios**:

1. **Given** 已加载可用慢流模型且开启“中文核对提示”开关，**When** 用户输入带小语法错误的英文句（如冠词/拼写/语序错误）、中英混杂句或中文意图句，**Then** 主输出展示纠错或意译后的**完整地道英文整句**，次要提示行展示简短简体中文核对句。
2. **Given** 当前模型档位为 Low（3B）、Medium（7B）或 High（14B）任一档位，**When** “中文核对提示”开关处于开启态，**Then** 慢流均在单次推理内请求并解析 `英文整句<<<ZH_GLOSS>>>中文核对句`；关闭开关时仅请求英文主输出且不产生分隔符。
3. **Given** 模型输出未遵守格式（如未返回分隔符或某段为空），**When** 后端解析输出，**Then** 兜底保留完整英文主输出并隐藏空次提示，绝不向用户界面泄漏原始分隔符标记。

---

### User Story 2 - 默认 Enter 提交英文，Alt/Option+Enter 提交中文核对句 (Priority: P1)

用户在确认输入时，直接按 `Enter`（无论在系统输入法还是工作台）默认提交慢流生成的地道英文整句；当用户偶有需要直接发送中文核对句时，按下 `Alt+Enter`（macOS 下为 `Option+Enter`）即可改为提交中文核对句。当模型不可用或慢流尚在生成中未就绪时，按 `Enter` 或 `Alt+Enter` 均安全回退提交快流规整结果或原文本。

**Why this priority**: 提交键语义反转是将“英文主输出”落到实际打字工作流闭环的关键交互。

**Independent Test**: 分别在工作台 `confirmWorkbench(bool commitSecondaryChinese)` 与系统输入法 `handleImeKeyDown` / `handleImeKeyEvent` 测试 `Ready` 态、未就绪 `Generating`/`Debouncing` 态以及模型不可用态下 `Enter` 与 `Alt/Option+Enter` 的提交内容和空闲态透传。

**Acceptance Scenarios**:

1. **Given** 慢流已处于 `Ready` 状态且产出英文主句与中文核对句，**When** 用户在系统输入法或工作台按下普通 `Enter`，**Then** 提交并上屏/写入剪贴板的文本为**英文主句**，随后重置组字会话。
2. **Given** 慢流已处于 `Ready` 状态且存在非空中文核对句，**When** 用户按下 `Alt+Enter`（macOS 为 `Option+Enter`），**Then** 提交并上屏/写入剪贴板的文本为**中文核对句**，随后重置组字会话。
3. **Given** 慢流仍在 `Debouncing` / `Generating` / `Stale` 未完成，或本地模型不可用、或中文核对开关已关闭导致中文核对句为空，**When** 用户按 `Enter` 或 `Alt+Enter`，**Then** 一律安全回退提交当前快流规整化文本（或原输入文本），绝不提交空串。
4. **Given** 系统输入法处于空闲态（预编辑为空），**When** 用户按下 `Option+Enter` / `Alt+Enter`，**Then** 返回未消费（`consumed = false`）并透传给宿主应用。

---

### User Story 3 - 慢流推理协作式取消与过期结果防污染 (Priority: P2)

当用户在慢流模型尚未生成完毕时继续打字编辑、点击按 `Enter` / `Alt+Enter` 提前提交或按 `Esc` 取消会话，后端向正在运行的模型推理发出协作式取消信号，使其在下一个 token 解码前迅速中止并释放单上下文占用；任何已取消或属于旧版本会话的结果绝不会延迟回写到当前或下一次输入预览中。

**Why this priority**: 单 `llama_context` 不支持并发 decode，不具备中止与版本号隔离会导致继续打字或快速重启会话时新请求被旧推理长时间阻塞甚至被旧结果覆盖，同时也是二期按需教学提示（🎓）“输入或提交即丢弃未完成生成”的必备底座。

**Independent Test**: 构造带阻塞/长循环或真实模型下的中断场景，验证取消令牌置位后生成循环提前终止返回空串、并发线程串行受互斥保护不崩溃、以及提交/重置会话后旧后台回调到达时主预览与状态不被旧结果覆盖。

**Acceptance Scenarios**:

1. **Given** 后台线程正在执行慢流推理且传入原子取消令牌，**When** 在 token 采样循环期间取消令牌被置为 `true`，**Then** 推理立即停止不再继续 decode 后续 token 并安全清理采样器返回空文本。
2. **Given** 用户在前一轮慢流处于 `Generating` 期间按 `Enter` 提交、按 `Esc` 清空会话或继续键入新字符引发防抖更新，**When** 原先正在飞的旧后台任务随后完成并返回主线程，**Then** 调度器完成标记被正确归位以避免死锁，但该过期结果被严格丢弃，不得污染当前界面文本与状态。

---

### Edge Cases

- **单模型上下文线程安全**：`LlmEngine` 持有单一 `llama_context *m_ctx`；即使旧任务尚未退出线程，新请求在真正调用 `llama_decode` 前必须等待引擎内部互斥锁，而协作式取消能在几个 token 耗时内让旧任务迅速释放锁，避免并发访问同一上下文引发崩溃。
- **macOS `Option+Return/Enter` 与空闲态透传**：仅在预编辑态（`hasMarkedText`）且不含 `.command`/`.control`/`.shift`（或遵循仅含 `.option` 放行）的 `Return`/`KeypadEnter`（`keyCode == 36 || keyCode == 76`）放行给后端；空闲态或含其它修饰键保持原重置透传行为。
- **QML 主工作台开关与标题语义同步**：保留现有 Qt 属性名 `learningTipEnabled` / `learningTipText` / `learningTipVisible` 以兼容既有内部绑定及一期范围最小化，但在 UI 文案上改为面向用户准确的“中文核对提示（默认开启）”、“慢流 AI 标准英文译写”与“Enter 提交英文 · Alt+Enter 提交中文”。

## Requirements *(mandatory)*

### Functional Requirements

- **FR-001**: `LlmEngine::generate` MUST 支持将默认主输出定位于“完整、自然、已纠错的地道英文整句”（逐成分忠实保留输入原句核心语义并修正英文语法/拼写/冠词/搭配问题，对拼音与中文部分意译为自然英语，不省略主语或谓语），并使用明确无自相矛盾的双套系统提示词（不含次提示时仅输出英文；包含次提示时输出 `英文主句 + <<<ZH_GLOSS>>> + 简短简体中文核对句`）与多场景 few-shot 示例。
- **FR-002**: 分隔符常量 `LlmEngine::kLearningTipSeparator` MUST 更新为 `"<<<ZH_GLOSS>>>"`，且开启次要核对提示时 MUST 对 Low（3B）、Medium（7B）与 High（14B）全部可用模型档位生效（受 `learningTipEnabled` 开关控制，默认开启）。
- **FR-003**: `SessionController` 与 QML 工作台 MUST 将默认提交（`Enter` / `confirmWorkbench(false)`）语义定义为优先提交慢流英文主输出，将 `Alt+Enter`（macOS 为 `Option+Enter`，QML `Qt.AltModifier`，workBench `confirmWorkbench(true)`）定义为优先提交慢流次要中文核对句；两者在慢流非 `Ready` 或对应目标结果为空时 MUST 安全回退至当前快流规整文本（或原输入文本）。
- **FR-004**: macOS IMKit 客户端（`BabelInputController.swift`）MUST 在预编辑态下（`hasMarkedText`、无 `.command`/`.control`）放行 `.option` + `Return`/`KeypadEnter`（`keyCode 36/76`）发往后端；空闲态下 `Option+Enter` MUST 保持透传宿主应用（`consumed = false`）。
- **FR-005**: `LlmEngine::generate` MUST 新增可选取消令牌参数（`const std::atomic<bool> *cancelFlag = nullptr`，保持现有 2 参调用兼容）及引擎内部互斥锁守护，在每次 token 生成循环检查取消令牌并在置位时立即提前终止生成返回空字符串；`SessionController` MUST 维护生成版本号与当前活跃取消令牌，在会话重置、提交或新输入到来时取消在飞旧任务，并在主线程回写前校验未取消且版本号匹配，仅归位调度器状态并丢弃过期内容。
- **FR-006**: 工作台 UI（[Main.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/Main.qml) 与 [SettingsPanel.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/SettingsPanel.qml)）与系统输入法（[CandidatePanel.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/CandidatePanel.swift)）的文案与提示 MUST 与新主次定位对齐（如主预览标题改为“慢流 AI 标准英文译写”，开关文案改为“中文核对提示（默认开启）”，副提示行不再误导为英文学习提示）。

### Out of Scope（超出显式需求边界，留待二期 Feature）

以下事项明确属于第二期交互与 UI 重构特性，**MUST NOT** 在本特性中实现（宪章原则 I）：
- 调试主窗口右上角齿轮图标切换独立设置页，以及将原右侧区域改造为教学提示面板。
- 系统输入法浮窗改造为“一行两列 T 字布局”、竖排候选及每页候选数从 `9` 收紧为 `5`。
- 按需触发的博士帽 🎓 图标点击交互、`Alt+/`（macOS `Option+/` `keyCode == 44`）快捷键、独立 `REQUEST_TEACHING_TIP` IPC 请求与详细语法纠错/生词对照教学提示生成。
- 调整快流词频排序规则或修改与慢流主输出无关的分词/候选逻辑。

### Key Entities

- **StandardOutputPreview**：整句慢流标准输出结果实体，`content` 语义变更为“完整地道英文整句”。
- **ParsedLearningTipOutput / SecondaryChineseGloss**：复用 `learningTipText` / `learningTipVisible` 与 IPC `learningTip` 传输通道的次要结果，语义变更为“简短简体中文语义核对句”（分隔符 `<<<ZH_GLOSS>>>`）。
- **SlowPathCancellationToken (`std::atomic<bool>`) & `m_slowPathGenerationSeq`**：控制单个 `llama_context` 协作式提前中止与防止旧世代异步回调污染 UI 状态的同步实体。

## Success Criteria *(mandatory)*

### Measurable Outcomes

- **SC-001**: 在本地 3B 与 7B 真实模型回归中，针对带语法错误的完整英文句（如冠词/时态错误）、中英混杂草稿及中文拼音句，慢流主输出均给出语法正确的完整英文整句，不出现只保留半截名词短语或泄漏 `<<<ZH_GLOSS>>>` 标记的问题。
- **SC-002**: Low（3B）、Medium（7B）、High（14B）全部档位在开关开启时均能解析并展示非空中文核对句，关闭开关后 100% 不包含分隔符并立即清空已展示中文核对提示。
- **SC-003**: `Enter` 与 `Alt/Option+Enter` 在 `Ready`、`Debouncing`/`Generating`/`Stale` 与模型不可用全状态下提交语义 100% 符合预期且不提交空串，空闲态 `Option+Enter` 100% 返回 `consumed = false`。
- **SC-004**: 取消令牌置位时 `LlmEngine::generate` 立即提前退出，会话重置/提交后的旧异步生成回调 0 次覆盖新会话预览，全量 CTest 与 Swift 6 IMKit 构建 100% 通过。

## Assumptions

- `CandidatePanel.swift` 上栏已具备 `previewLabel` + `tipLabel` 双行结构，一期复用该通道直接承载“英文主句 + 中文核对句”而无需改动浮窗结构（由源码 [CandidatePanel.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/CandidatePanel.swift#L48-L69) 客观证实）。
- 现有 `FastCorrector` 排序规则本就按 `ExactEnglish > 国罗 > 全拼 > 小鹤` 且 `PrefixEnglish` 优先（由源码 [FastCorrector.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.cpp#L150-L350) 客观证实），一期无需改动。
- 二期涉及系统输入法 `Alt+/`（macOS `Option+/` 对应物理 `keyCode == 44`，可规避 macOS `Option+/` 产出 `÷` 字符的歧义）等交互已明确切分至下一期。
