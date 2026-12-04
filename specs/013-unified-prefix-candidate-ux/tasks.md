# Tasks: 统一渐进式前缀候选与纯手动消歧交互

**Input**: Design documents from `/specs/013-unified-prefix-candidate-ux/`
**Prerequisites**: [plan.md](file:///Users/Larry/Projects/pnnh/babel/specs/013-unified-prefix-candidate-ux/plan.md) (required), [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/013-unified-prefix-candidate-ux/spec.md) (required), [research.md](file:///Users/Larry/Projects/pnnh/babel/specs/013-unified-prefix-candidate-ux/research.md), [data-model.md](file:///Users/Larry/Projects/pnnh/babel/specs/013-unified-prefix-candidate-ux/data-model.md), [unified-candidate-and-ipc-contract.md](file:///Users/Larry/Projects/pnnh/babel/specs/013-unified-prefix-candidate-ux/contracts/unified-candidate-and-ipc-contract.md), [quickstart.md](file:///Users/Larry/Projects/pnnh/babel/specs/013-unified-prefix-candidate-ux/quickstart.md)

**Tests**: 本特性涉及核心检索、排序、IPC 协议与会控状态契约重大重构，已按 [plan.md](file:///Users/Larry/Projects/pnnh/babel/specs/013-unified-prefix-candidate-ux/plan.md) Constitution VI（预授权质量基线）纳入对应单元与性能回归测试更新任务，确保迁移旧断言并覆盖 `SC-001`–`SC-005`。

**语言（宪章《语言与文档规范》）**：任务描述 MUST 使用简体中文；文件路径、符号名、命令可保留英文。

## Format: `[ID] [P?] [Story] Description`

- **[P]**: 可并行执行（涉及不同文件，对未完成前置任务无强依赖）
- **[Story]**: 仅用户故事阶段任务标注归属（`[US1]`、`[US2]`、`[US3]`）
- 所有任务均包含精确的仓库相对文件路径

---

## Phase 1: Setup（废弃模块清理与引用基线）

**Purpose**: 在修改核心接口前清理已确定废弃的模块文件并锁定全仓符号引用边界

- [X] T001 删除废弃的邻近键位权重模块 `babel/src/fastpath/KeyboardProximityMap.h` 与 `babel/src/fastpath/KeyboardProximityMap.cpp`
- [X] T002 核查仓库中对 `KeyboardProximityMap`、`queryByAbbrev`、`queryExactAbbrev`、`queryImePinyin`、`enableProximityFallback`、`isPinyinGuided` 与 `latinOriginLengthMismatch` 的全部引用清单，确认目标改动范围无遗漏（范围见 `babel/src/`、`macos/` 与 `tests/`）

---

## Phase 2: Foundational（核心数据结构与双 Trie 基础设施重构）

**Purpose**: 改造支撑所有用户故事的基础 Trie 检索结构、候选格位实体与 options 接口

**⚠️ CRITICAL**: 所有用户故事阶段均依赖本阶段提供的底层类型、枚举与限深检索能力，MUST 优先完成

- [X] T003 [P] 重构 `babel/src/fastpath/PinyinTrie.h` 与 `babel/src/fastpath/PinyinTrie.cpp`：移除 `m_abbrevRoot`、`queryByAbbrev()` 与 `queryExactAbbrev()`（跳过简拼 Trie 构建）；为 `TrieMatch` 新增 `matchedPinyin` 字段与静态常量 `kDefaultPrefixOverreach = 6`；在 `collectCandidates()` 限深遍历子树时累计并返回命中的完整拼音串
- [X] T004 [P] 扩展 `babel/src/fastpath/EnglishWordList.h` 与 `babel/src/fastpath/EnglishWordList.cpp`：新增 `kDefaultMaxPrefixOverreach = 6`；为 `queryByPrefix()` 增加 `maxOverreach` 参数并改为限深子树收集（而非直接返回可能包含超长词的 `topIndices` 缓存），严格保证 `word.size() <= prefix.size() + maxOverreach` 且按词频降序返回
- [X] T005 [P] 重构 `babel/src/fastpath/PinyinLattice.h` 与 `babel/src/fastpath/PinyinLattice.cpp`：将 `CandidateEntry::Source` 更新为方案 B 6 层（`ExactEnglish`、`ExactPinyinChar`、`ExactPinyinWord`、`PrefixEnglish`、`PrefixPinyinChar`、`PrefixPinyinWord`）与 `Passthrough`，新增 `displayText` 字段并移除 `latinOriginLengthMismatch`；`PinyinLatticeCell` 移除 `isPinyinGuided` 并新增 `isZeroHitAlphabetic = false`；`toDisplayText()` 与 `toAnnotatedPromptText()` 统一收口为策略 A（仅 `manualOverride` 非空时替换，其余一律保留 `originalToken`）
- [X] T006 精简 `babel/src/fastpath/FastCorrector.h`：`FastCorrectorOptions` 移除 `enableProximityFallback` 并新增 `maxPrefixOverreach = 6`；移除 `ImeCandidate`、`ImeSegmentationResult`、`queryImePinyin()`、`editDistanceFallbackCandidates()`、`weightedEditDistance()` 与 `m_entriesByPinyinLength` 声明

**Checkpoint**: 基础设施就绪 — 可按优先级或独立分支推进 US1、US2 与 US3

---

## Phase 3: User Story 1 - 统一空格分词、显式手动选择与严格全拼输入 (Priority: P1) 🎯 MVP

**Goal**: 彻底移除反引号 `` ` `` 引导、免空格快捷分隔符、多音节连打切分合成、简拼与邻近键位容错；以自然空白/标点统一分词并实施“不选词则原样保留（策略 A）”的精确合并检索。

**Independent Test**: 在 `FastCorrectorTest` / `PinyinTrieTest` / `PinyinLatticeTest` 中输入 `"he"`、``"`wo"``、`"wojintian"` 与误触串，验证不按数字选词时预览恒为原文、`` ` `` 按独立标点处理、`"wojintian"` 不被自动切分为多字且无简拼/编辑距离候选项产出。

### Implementation for User Story 1

- [X] T007 [US1] 重构 `babel/src/fastpath/FastCorrector.cpp` 分词与过时路径清理：移除 `KeyboardProximityMap.h` 引用、`validPinyinSyllables()`/`validPinyinPrefixes()`、`segmentContiguousPinyin()`/`segmentRawPinyin()`、`synthesizeMultiSyllableCandidate()`、`editDistanceFallbackCandidates()`/`weightedEditDistance()` 与 `queryImePinyin()`；将 `` ` `` 纳入 `isWordBoundaryDelimiter()` 标点集合，并移除 `buildLattice()` 中的反引号特判引导分支
- [X] T008 [US1] 在 `babel/src/fastpath/FastCorrector.cpp` 实现纯 ASCII 字母词元的统一精确匹配（`ExactEnglish` + 经 UTF-8 码点 `countUtf8CodePoints()` 判定的 `ExactPinyinChar` 与 `ExactPinyinWord`）及跨层去重，非字母词元统一生成单条 `Source::Passthrough`（保持策略 A 原样透传）
- [X] T009 [P] [US1] 更新 `tests/fastpath/PinyinTrieTest.cpp` 与 `tests/fastpath/PinyinLatticeTest.cpp`：移除简拼 `queryByAbbrev` 与 `EditDistanceFallback`/`latinOriginLengthMismatch`/`isPinyinGuided` 旧断言，补充 `matchedPinyin` 校验与策略 A `toDisplayText()`/`toAnnotatedPromptText()` 原样保留及 `manualOverride` 覆盖用例
- [X] T010 [US1] 更新 `tests/fastpath/FastCorrectorTest.cpp`（US1 场景）：移除反引号引导、连打多音节合成与 `enableProximityFallback` 旧用例，新增反引号作为普通标点切分、`"wojintian"` 不自动拆词、无简拼/容错兜底以及未选词原样透传验证（`SC-001`）

**Checkpoint**: User Story 1 已具备可独立编译验证的 MVP 行为（统一分词 + 策略 A + 精确合并查表）

---

## Phase 4: User Story 2 - 统一渐进前缀匹配、分层排序与“全拼+汉字”候选展示 (Priority: P1)

**Goal**: 为长度 `>= 2` 的字母词元启用统一最大溢出 `6` 字母的渐进前缀检索（长度 `1` 仅精确匹配），按方案 B 六层顺序排列并实施首页 9 槽位跨类配额让渡；对拼音候选渲染 `<完整拼音> <目标汉字>`，选词时仅写入纯净目标字符并立即收起候选框。

**Independent Test**: 分别输入 `"a"`、`"mu"`、`"he"`、`"hei"`，验证长度为 `1` 不出前缀、`"mu"` 前缀键长度恒 `<= 8`、`"he"` 首页同时涵盖英文与拼音单字/词组且展示为 `hei 黑` / `heqi 和气`，选中后仅替换成 `黑` / `和气` 并收起候选框，真实词库下仍 `<15ms`。

### Implementation for User Story 2

- [X] T011 [US2] 在 `babel/src/fastpath/FastCorrector.cpp` 实现渐进前缀检索与方案 B 排布：长度 `== 1` 时跳过前缀、长度 `>= 2` 时以 `m_options.maxPrefixOverreach`（默认 `6`）检索 `PrefixEnglish`/`PrefixPinyinChar`/`PrefixPinyinWord`；执行首页 9 槽位跨类配额（精确项全量置顶，余槽按三类前缀各上限 `3` 并按同顺序顺延补满）及上限 `90` 条分页展开；为所有拼音候选组装 `<matchedPinyin> <surfaceForm>` 到 `displayText`
- [X] T012 [US2] 更新 `babel/src/session/SessionController.cpp` 候选展示与选词行为：将 `currentCandidates()`、`candidateList()` 与 `buildImePreeditResponse()` 输出文本切换为 `CandidateEntry::displayText`；在 `selectCandidate()` 将纯净 `surfaceForm` 写入 `m_manualOverrides[tokenIdx]` 后立即置 `m_candidatesDismissedByEsc = true` 收起当前候选栏并刷新信号
- [X] T013 [P] [US2] 更新 `tests/fastpath/EnglishWordListTest.cpp` 与 `tests/fastpath/FastCorrectorTest.cpp`（US2 场景）：补充 `EnglishWordList::queryByPrefix(..., maxOverreach)` 裁剪边界（`len <= input + 6` 且不漏高频合规词）、长度 `1` 无前缀、方案 B 六层顺序、首页 9 槽位跨类配额让渡及 `<完整拼音> <汉字>` 格式校验（`SC-002`–`SC-004`）
- [X] T014 [P] [US2] 更新 `tests/fastpath/FastCorrectorRealDictionaryPerformanceTest.cpp`：将原反引号性能用例改造为普通高频 2–3 字母输入测试，验证真实 Rime 全量词库开启 `maxOverreach = 6` 渐进前缀后单次 `buildLattice()` 延迟依然严格满足 `<15ms`

**Checkpoint**: User Story 1 与 User Story 2 共同构成核心检索与展示完整引擎能力

---

## Phase 5: User Story 3 - 零命中中性提醒与双端一致交互体验 (Priority: P2)

**Goal**: 当纯字母词元在三类词库中零命中时，在主窗口工作台与 macOS IMKit 前端一致呈现只读中性提示（数字/标点不触发、按 `1–9` 零误上屏、首段 `Esc` 可收起），并确保两前端入口与键位行为完全对齐。

**Independent Test**: 在工作台（`SessionControllerTest` + `Main.qml`）与 IMKit IPC 测试链路（`IpcProtocolTest` + macOS 客户端）中分别输入 `"wojintian"`、`"123"`、`","` 与退格至 `"wo"`，核查 `candidateHintText` / IPC `candidateHint`、`activeCandidateCell()` 防误选、两段 `Esc` 收起与双端展示一致性。

### Implementation for User Story 3

- [X] T015 [US3] 在 `babel/src/fastpath/FastCorrector.cpp`、`babel/src/session/SessionController.h` 与 `babel/src/session/SessionController.cpp` 实现零命中提醒状态机：字母词元零命中置 `isZeroHitAlphabetic = true`；在 `SessionController` 新增只读 `Q_PROPERTY(QString candidateHintText READ candidateHintText NOTIFY currentCandidatesChanged)` 返回 `"词表暂无匹配项，可继续输入或按空格拆分"`；确保零命中时 `activeCandidateCell() == nullptr`（`1–9` 不上屏）、`dismissCandidates()` 同时支持收起提示文案，并在 `handleImeKeyDown()` 空组字态入口移除 `` ` `` 触发仅保留英文字母入口
- [X] T016 [P] [US3] 扩展 `babel/src/ipc/IpcMessage.h` 与 `babel/src/ipc/IpcMessage.cpp`：`KeyDownResponsePayload` 新增 `std::string candidateHint`，并在 `makeKeyDownResponse()` 序列化 `"candidateHint"` JSON 字段；同步更新 `SessionController::buildImePreeditResponse()` 写入 `candidateHintText().toStdString()`
- [X] T017 [P] [US3] 更新桌面主窗口工作台 `babel/content/Main.qml`：移除顶部指引与输入框 placeholder 中关于 `` ` 引导拼音 `` 的文案；候选栏绑定 `SessionController.candidateHintText` 在无候选且提示非空时以中性只读文本呈现；顺带移除第 139 行 `012` 遗留失效条件 `&& !floatingWindow.visible` 避免光标移动触发 `ReferenceError`
- [X] T018 [P] [US3] 更新 macOS IMKit 前端 `macos/BabelInputMethod/IpcClient.swift`、`macos/BabelInputMethod/BabelInputController.swift` 与 `macos/BabelInputMethod/CandidatePanel.swift`：`KeyDownResult` 解析并暴露 `candidateHint`；控制器在 `candidateHint` 非空时保持面板显示并透传给 `CandidatePanel.update(...)`；面板在 `candidates.isEmpty && !candidateHint.isEmpty` 时渲染无数字编号与高亮的中性只读提示标签
- [X] T019 [US3] 更新 `tests/session/SessionControllerTest.cpp` 与 `tests/ipc/IpcProtocolTest.cpp`：移除已删 `queryImePinyin` 旧测试；新增 `candidateHintText` 零命中展示、数字/标点不触发、按 `1–9` 零误上屏、退格恢复候选、选词写纯目标文本并自动收起候选、两段 `Esc` 收起提示、移除 IMKit `` ` `` 入口及 IPC `"candidateHint"` JSON 校验用例（`SC-004`、`SC-005`）

**Checkpoint**: 全部 3 个用户故事及桌面主窗口 + macOS IMKit 双端一致性全部就绪

---

## Phase 6: Polish & Cross-Cutting Concerns（全量编译回归与双端验收）

**Purpose**: 验证跨模块构建、全部测试套件与快速指南验收闭环

- [X] T020 执行全量编译与自动化回归测试 `cmake --build build/macos --parallel 8 && ctest --test-dir build/macos -C Debug --output-on-failure`，确认 0 编译警告/错误及 100% CTest 用例通过
- [X] T021 对照 `specs/013-unified-prefix-candidate-ux/quickstart.md` 逐项复核 6 组端到端验收场景与 `spec.md` `SC-001`–`SC-005`，并做全仓检索确认无任何已删废弃符号残留

---

## Dependencies & Execution Order

### Phase Dependencies

- **Setup (Phase 1)**: 无前置依赖 — 立即执行清理与引用确认
- **Foundational (Phase 2)**: 依赖 Phase 1 完成 — **阻塞全部用户故事（US1–US3）**
- **User Story 1 (Phase 3 - P1)**: 依赖 Phase 2（`T003`、`T005`、`T006`）
- **User Story 2 (Phase 4 - P1)**: 依赖 Phase 2（`T003`、`T004`、`T005`、`T006`）与 Phase 3 `T007`/`T008`（同在 `FastCorrector.cpp` 按序叠加前缀与方案 B 排序）
- **User Story 3 (Phase 5 - P2)**: 依赖 `T005`/`T008`/`T011`（`isZeroHitAlphabetic` 与统一检索入口）及 `T012`（`SessionController` 候选输出改造）；其内部 `T016`/`T017`/`T018` 可与 `T015` 就绪后的测试同步并行推进
- **Polish (Phase 6)**: 依赖 Phase 3–5 全部完成

### Parallel Opportunities

- **Phase 2 内部并行**: `T003`（`PinyinTrie`）、`T004`（`EnglishWordList`）、`T005`（`PinyinLattice`）彼此无源码冲突，可同时并行修改。
- **Phase 3 & 4 测试更新并行**: `T009`（`PinyinTrieTest` / `PinyinLatticeTest`）、`T013`（`EnglishWordListTest` / `FastCorrectorTest`）、`T014`（真实词库性能测试）与无冲突前端模块可按文件组并行。
- **Phase 5 多文件并行**: `T016`（C++ IPC 报文）、`T017`（QML 工作台）、`T018`（macOS Swift 客户端）相互修改完全不同的目录与文件，可在 `T015` 契约确定后并行实施。

---

## Parallel Example: Foundational & User Story 3

```bash
# Phase 2 基础设施层可同时启动 3 个并行任务：
Task: "T003 [P] 重构 PinyinTrie.{h,cpp}（新增 matchedPinyin、maxOverreach=6、移除 Abbrev）"
Task: "T004 [P] 扩展 EnglishWordList.{h,cpp}（queryByPrefix 支持 maxOverreach=6 限深子树）"
Task: "T005 [P] 重构 PinyinLattice.{h,cpp}（方案 B 枚举、displayText、isZeroHitAlphabetic、策略 A）"

# Phase 5 双端契约确定后可并行推进各端适配：
Task: "T016 [P] [US3] 扩展 IpcMessage.{h,cpp} 新增 candidateHint 字段"
Task: "T017 [P] [US3] 更新 babel/content/Main.qml 零命中绑定并清理 !floatingWindow.visible"
Task: "T018 [P] [US3] 更新 macOS Swift 客户端 IpcClient/BabelInputController/CandidatePanel"
```

---

## Implementation Strategy

### MVP First（User Story 1 核心收敛）

1. 完成 **Phase 1（T001–T002）** 与 **Phase 2（T003–T006）** 基础结构收敛；
2. 完成 **Phase 3（US1：T007–T010）** 后立即运行 fastpath 测试 — 此时即已完成反引号、连打、简拼、容错拆除与策略 A 精确合并查表 MVP；
3. 随后连续完成 **Phase 4（US2：T011–T014）** 交付渐进前缀补全（`>=2`、`+6`）与方案 B 首页配额排序，形成完整 P1 快流检索体验。

### Incremental Delivery

1. Setup + Foundational → 基础数据结构编译通过；
2. US1 → 统一分词 + 策略 A 独立验证通过（MVP）；
3. US2 → 渐进前缀 + 方案 B + `<全拼> <汉字>` 独立验证通过 + `<15ms` 真实词库性能复核；
4. US3 → 零命中中性提醒 + 工作台与 macOS IMKit 双端一致性闭环 + 全面 CTest 回归。

---

## Notes

- 所有 `[P]` 任务均基于文件路径隔离与前置依赖检查标注；涉及同文件增量编辑的任务（如 `FastCorrector.cpp` 上的 `T007` → `T008` → `T011` → `T015`）严格串行编号。
- 实施前应确认 `build/macos` 存在或按既有 `cmake` 预设完成配置，确保 `T020` 能立即编译及 ad-hoc 签名后运行全部 `CTest`。
