# Tasks: 反引号引导精确拼音与非破坏性候选交互（011-backtick-pinyin-candidate-ux）

**Input**: Design documents from `/specs/011-backtick-pinyin-candidate-ux/`

**Prerequisites**: `plan.md`（必需）、`spec.md`（必需）、`research.md`、`data-model.md`、`contracts/session-candidate-ux-contract.md`、`quickstart.md`

**语言（宪章《语言与文档规范》）**：任务描述 MUST 使用简体中文；文件路径、符号名、命令可保留英文。

**Organization**: 任务按用户故事组织，支持分阶段独立实现、测试与增量交付。

## Format: `[ID] [P?] [Story] Description`

- **[P]**: 可并行执行（涉及不同文件，对未完成前置任务无阻塞依赖）
- **[Story]**: 所属用户故事标签（`[US1]`、`[US2]`、`[US3]`、`[US4]`）
- 所有任务均附精确仓库相对文件路径

---

## Phase 1: Setup（基础配置与结构体增量）

**Purpose**: 引入快流配置结构与格位模型增量字段，为后续核心逻辑变更提供公共数据结构基础。

- [X] T001 在 `babel/src/fastpath/FastCorrector.h` 中定义 `FastCorrectorOptions`（`enableProximityFallback = false`、`enableEnglishCandidates = true`），并新增支持传入 `options` 的构造函数重载声明及 `kTopKCandidates` 文档更新
- [X] T002 [P] 在 `babel/src/fastpath/PinyinLattice.h` 的 `PinyinLatticeCell` 中新增 `bool isPinyinGuided = false` 与 `QString manualOverride` 字段及中文注释

---

## Phase 2: Foundational（阻塞前置：格位渲染与会话控制器接口骨架）

**Purpose**: 打通格位手动纠偏输出、英文纯文本透传与会话控制器接口声明，作为 US1–US4 的共同契约边界。

**⚠️ CRITICAL**: 所有用户故事均依赖本阶段提供的底层接口与格位渲染能力。

- [X] T003 在 `babel/src/fastpath/PinyinLattice.cpp` 中更新 `toDisplayText()` 与 `toAnnotatedPromptText()`：优先输出 `manualOverride`、未引导英文格位（`!isPinyinGuided`）恒透传纯文本不带歧义括号、已引导拼音格位剥离前导 `` ` `` 符号
- [X] T004 在 `babel/src/session/SessionController.h` 中声明 `debugPreviewText`、`currentCandidatePage`、`totalCandidatePages`、`hasPreviousCandidatePage`、`hasNextCandidatePage` 只读属性，`previousCandidatePage()`/`nextCandidatePage()`/`dismissCandidates()` 可调用槽方法，`debugPreviewTextChanged()` 信号，以及 `m_overrideTokens`/`m_manualOverrides`/`m_debugPreviewText`/`m_candidatePageIndex`/`m_candidatesDismissedByEsc` 成员变量（移除 `m_imeAllCandidates`/`m_imeHistoryStack` 双轨成员声明）

**Checkpoint**: 格位渲染与控制器接口契约已就绪，各用户故事可依序或并行展开实现。

---

## Phase 3: User Story 1 - 反引号引导精确拼音与英文默认补全候选 (Priority: P1) 🎯 MVP

**Goal**: 实现半角反引号 `` ` `` 按单词连续串引导精确全拼（默认关闭邻近键位容错与前缀溢出），保持英文默认拼写补全且彻底隔离英汉候选，并同步更新系统输入法（IMKit）端入口。

**Independent Test**: 输入 ``I today `bu `za `xiang `chi `fan`` 与英文前缀 `tod`，验证英文不误出汉字、`` `za `` 第 1 页出现“咋”且无 `zap`/`zai` 噪声、IMKit 空组字态可由 `` ` `` 起始并共享同套候选逻辑。

- [X] T005 [US1] 在 `babel/src/fastpath/FastCorrector.cpp` 中实现 `` ` `` 反引号按词连续串分词（遇到非空白后的 `` ` `` 切分为新词、孤立 `` ` `` 作为 `Passthrough` 原样透传），并将格位候选池上限 `kTopKCandidates` 放宽至 `90` 条
- [X] T006 [US1] 在 `babel/src/fastpath/FastCorrector.cpp` 中彻底隔离英文与拼音路径：未引导词在 `enableEnglishCandidates` 为 `true` 时仅走英文原词置顶与前缀补全；`` ` `` 引导词剥离前缀后仅走精确全拼匹配（`queryExactFullPinyin`）与连打多音节精确切分合成，且仅当 `enableProximityFallback == true` 时才触发 `editDistanceFallbackCandidates()`（默认关闭邻近纠偏与前缀溢出）
- [X] T007 [US1] 在 `babel/src/session/SessionController.cpp` 的 `handleImeKeyDown()` 中放开空组字态接纳 `` ` `` 起始字符，并将 `syncImeComposingPipeline()` / `buildImePreeditResponse()` 收敛至统一 `SessionController` 当前锚定格位候选池（消除 `m_imeAllCandidates` 双轨检索分叉）
- [X] T008 [P] [US1] 更新并补充 `tests/fastpath/FastCorrectorTest.cpp`，覆盖 `` ` `` 引导精确全拼、`` `za `` 精确字优先且无前缀溢出干扰、未引导英文仅返回英文补全不混入汉字、默认关闭邻近容错及显式传入 `enableProximityFallback = true` 的历史回归验证
- [X] T009 [P] [US1] 更新并补充 `tests/fastpath/PinyinLatticeTest.cpp`，覆盖 `isPinyinGuided` 剥离 `` ` `` 输出、`manualOverride` 覆盖快流 `toDisplayText()` 与慢流 `toAnnotatedPromptText()` 及未引导英文纯文本透传

**Checkpoint**: 此时 US1 端到端 MVP 已可独立通过 `FastCorrectorTest` 与 `PinyinLatticeTest` 验证，彻底消除英汉混淆与前缀污染。

---

## Phase 4: User Story 2 - 候选栏多页翻页、两段式 Esc 与数字输入协同 (Priority: P1)

**Goal**: 三端统一实现 `-`/`=` 多页翻页与左右小三角箭头指示、候选空/非空态 `1`–`9` 与 `-`/`=` 协同录入，以及一致的两段式 `Esc`（先关候选栏，为空后再清空/关窗/取消组字）。

**Independent Test**: 触发大于 9 条候选，验证首页/中页/末页左右三角箭头显隐、`-`/`=` 及点击箭头翻页；按一次 `Esc` 收起候选栏后录入数字 `0`–`9` 与 `-`/`=`，再按一次 `Esc` 验证清空/关窗。

- [X] T010 [US2] 在 `babel/src/session/SessionController.cpp` 中实现多页切片 `currentCandidates()`、翻页槽方法 `previousCandidatePage()`/`nextCandidatePage()`、分页边界只读属性及 `dismissCandidates()` 两段式 `Esc` 状态管理（原文文本改变或锚定词下标切换时自动复位 `m_candidatesDismissedByEsc` 与页码）
- [X] T011 [US2] 在 `babel/src/session/SessionController.cpp` 的 `handleImeKeyDown()` 中同步实现两段式 `Esc`（候选非空时调用 `dismissCandidates()` 收起面板，为空时执行 `resetImeSession()`）以及候选空/非空态下 `1`–`9` 与 `-`/`=` 的协同放行/拦截逻辑
- [X] T012 [P] [US2] 在 `babel/content/Main.qml` 中为工作台候选栏接入 `-`/`=` 翻页快捷键、两段式 `Esc`、数字 `0`–`9` 协同录入，并在存在上一页/下一页时于候选栏最左/最右侧展示可点击的 `◀`/`▶` 三角指示箭头
- [X] T013 [P] [US2] 在 `babel/content/FloatingWindow.qml` 中为全局浮窗候选栏接入 `-`/`=` 翻页快捷键、两段式 `Esc`、数字 `0`–`9` 协同录入及最左/最右可点击 `◀`/`▶` 三角指示箭头
- [X] T014 [P] [US2] 在 `macos/BabelInputMethod/CandidatePanel.swift` 中为系统输入法候选面板增加左右 `◀`/`▶` 翻页小三角指示（分别受 `pageIndex > 0` 与 `pageIndex + 1 < totalPages` 控制独立显隐）

**Checkpoint**: 三端候选翻页、指示箭头、数字录入与两段式 `Esc` 协同全部就绪。

---

## Phase 5: User Story 3 - 非破坏性手动纠偏、词数组对齐与工作台常驻调试预览栏 (Priority: P1)

**Goal**: 实现选词不改写原始输入框文本，采用“按空格/标点拆词 + 首尾相同词对齐”维护等长手动纠偏数组，改动词自动清除纠偏，并在主窗口工作台常驻展示候选栏与新增的“调试预览”栏（浮窗与 IMKit 不显示）。

**Independent Test**: 对 ``I today `bu `za `xiang `chi `fan`` 选中 `咋` 后确认原文不变、调试预览与快/慢流均锁定 `咋`；首尾增删词纠偏不漂移，改动 `` `za `` 立即清空纠偏；浮窗与 IMKit 无调试栏。

- [X] T015 [US3] 在 `babel/src/session/SessionController.cpp` 中实现 `m_overrideTokens` 与等长 `m_manualOverrides` 的首尾相同词对齐算法、受编辑词纠偏自动清除逻辑，以及保留原始空白的 `m_debugPreviewText` 拼装与 `debugPreviewTextChanged()` 发射
- [X] T016 [US3] 在 `babel/src/session/SessionController.cpp` 中将 `selectCandidate(int number)`（及 IMKit 数字选词入口）统一改为非破坏性写入 `m_manualOverrides`（不再修改 `m_rawDraft` / `m_imeComposingText` 原文或发送替换文本信号），立即重算调试预览、快流规整化与慢流去噪提示并触发防抖
- [X] T017 [US3] 在 `babel/content/Main.qml` 中移除 `onCandidateReplacementReady` 覆写 `workbenchInput` 原文的逻辑，将候选栏改为始终可见（空候选时展示引导占位文案），并在候选栏与“快流整句规整化预览”之间新增常驻显示的“调试预览”栏（绑定 `SessionController.debugPreviewText`）
- [X] T018 [P] [US3] 在 `babel/content/FloatingWindow.qml` 中移除 `onCandidateReplacementReady` 覆写 `rawInput` 原文的逻辑，保持全局浮窗简洁不展示调试预览栏
- [X] T019 [US3] 在 `tests/session/SessionControllerTest.cpp` 中新增/更新单元测试，验证选词保持原文不变、词数组首尾对齐不漂移、修改已纠偏词清除纠偏、`-`/`=` 翻页与越界保护、两段式 `Esc` 及 IMKit `` ` `` 引导端到端一致性

**Checkpoint**: 主窗口调试台工作流完整闭环，非破坏性手动纠偏与三端统一逻辑均可通过自动化单测验证。

---

## Phase 6: User Story 4 - 主窗口与浮窗原始输入框纯 ASCII 输入约束 (Priority: P2)

**Goal**: 确保主窗口混合输入测试台与全局浮动窗口的原始输入框均禁止中文输入、拦截所有剪贴板粘贴操作，仅允许英文字母、数字 `0`–`9`、空格及半角特殊符号录入。

**Independent Test**: 尝试向主窗口与浮窗原始输入框键入中文、全角标点或通过快捷键/右键菜单粘贴混合文本，确认 0 非 ASCII 写入与 0 粘贴生效。

- [X] T020 [P] [US4] 在 `babel/content/Main.qml` 的 `workbenchInput` 上设置 `inputMethodHints: Qt.ImhLatinOnly`，拦截 `StandardKey.Paste` 与右键上下文菜单粘贴，并在文本变更回调中执行可打印 ASCII（`0x20`–`0x7E`）白名单过滤与光标位置保护
- [X] T021 [P] [US4] 在 `babel/content/FloatingWindow.qml` 的 `rawInput` 上设置 `inputMethodHints: Qt.ImhLatinOnly`，拦截 `StandardKey.Paste` 与右键上下文菜单粘贴，并在文本变更回调中执行可打印 ASCII（`0x20`–`0x7E`）白名单过滤与光标位置保护

**Checkpoint**: 原始输入框纯 ASCII 与禁粘贴策略在主窗口与浮窗同步落地。

---

## Phase 7: Polish & 跨切面验证

**Purpose**: 完成全量构建、单元测试回归以及对照验收指南的端到端质量验证。

- [X] T022 运行 `cmake --build build/macos --parallel 8` 验证 `babel_core`、`Babel` 及全部测试目标无警告/错误编译通过
- [X] T023 运行 `ctest --test-dir build/macos -C Debug -R "FastCorrectorTest|PinyinLatticeTest|SessionControllerTest|IpcProtocolTest" --output-on-failure` 并对照 `specs/011-backtick-pinyin-candidate-ux/quickstart.md` 完成端到端验证

---

## Dependencies & Execution Order

### Phase Dependencies

- **Phase 1 (Setup)**: 无前置依赖 — 可立即开始（`T001` 与 `T002` 修改不同文件，可并行）
- **Phase 2 (Foundational)**: 依赖 Phase 1 完成（`T003` 依赖 `T002`；`T004` 依赖 `T001`/`T002`） — **阻塞 Phase 3–5**
- **Phase 3 (US1)**、**Phase 4 (US2)**、**Phase 5 (US3)**: 均依赖 Phase 2 完成；其中建议按 `US1 → US2 → US3` 顺序推进，使 `SessionController.cpp` 的变更干净渐进
- **Phase 6 (US4)**: 主要为 QML 输入框约束（`T020` / `T021`），可与 Phase 4/5 的 QML 改动按各自文件并行或紧随其后执行
- **Phase 7 (Polish)**: 依赖 Phase 3–6 全部完成

### Parallel Opportunities

- **Setup 阶段**：`T001`（`FastCorrector.h`）与 `T002`（`PinyinLattice.h`）可并行
- **US1 测试阶段**：`T008`（`FastCorrectorTest.cpp`）与 `T009`（`PinyinLatticeTest.cpp`）可在 `T005`/`T006` 完成后并行编写
- **US2 UI 阶段**：`T012`（`Main.qml`）、`T013`（`FloatingWindow.qml`）与 `T014`（`CandidatePanel.swift`）修改完全不同端文件，可在 `T010`/`T011` 后三路并行
- **US4 输入约束阶段**：`T020`（`Main.qml`）与 `T021`（`FloatingWindow.qml`）可各自合并到 `Main.qml` / `FloatingWindow.qml` 的改动中同步完成

---

## Implementation Strategy

### MVP First（先交付 User Story 1）

1. 完成 **Phase 1 + Phase 2**（`T001`–`T004`），建立 ``isPinyinGuided``、``FastCorrectorOptions`` 与 ``SessionController`` 增量接口。
2. 完成 **Phase 3 (US1)**（`T005`–`T009`），实现 `` ` `` 引导精确拼音、关闭邻近键位与前缀溢出噪声、英文默认补全隔离以及 IMKit 入口同步。
3. 即可通过 `FastCorrectorTest` 与 `PinyinLatticeTest` 独立验证核心纠偏准确率提升。

### Incremental Delivery（逐故事递进交付）

4. 完成 **Phase 4 (US2)**（`T010`–`T014`）：打通三端 `-`/`=` 翻页、左右小三角箭头与两段式 `Esc` + 数字录入协同。
5. 完成 **Phase 5 (US3)**（`T015`–`T019`）：落地非破坏性词数组首尾对齐纠偏与主窗口常驻“调试预览”栏。
6. 完成 **Phase 6 (US4)**（`T020`–`T021`）及 **Phase 7**（`T022`–`T023`）：启用纯 ASCII / 禁粘贴约束并跑通全量构建与单元测试。
