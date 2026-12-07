---
description: "021-tab-candidate-selection 实现任务清单"
---

# Tasks: Tab 候选首项确认与移除分隔符隐式直出

**Input**: Design documents from `/specs/021-tab-candidate-selection/`

**Prerequisites**: `plan.md`、`spec.md`、`research.md`、`data-model.md`、`quickstart.md`

**Tests**: 按宪章原则 VI 及 `plan.md` 阶段 3 要求，针对受影响用例更新既有测试并补充 `Tab` 选词及边界单测。

**语言（宪章《语言与文档规范》）**：任务描述 MUST 使用简体中文；文件路径、符号名、命令可保留英文。

**Organization**: 任务按用户故事（US1 → US2 → US3）分组，支持独立实施与独立验证。

## Format: `[ID] [P?] [Story] Description`

- **[P]**: 可并行执行（涉及不同文件且无未完成前置依赖）
- **[Story]**: 任务所属用户故事（`[US1]`、`[US2]`、`[US3]`；Setup 与收尾阶段不标 Story）

---

## Phase 1: Setup（环境与引用基线核对）

**Purpose**: 在修改代码前确认本地构建可用并核对清理目标无遗漏

- [x] T001 核对现有构建环境可用性（执行 `cmake --build build -j` 基线检查）并确认 `autoResolveUnambiguous` / `autoResolvedSurface` 全部引用位置清单 in `specs/021-tab-candidate-selection/research.md`

---

## Phase 2: Foundational（公共模型清理前置）

**Purpose**: 简化 `PinyinLatticeCell` 与 `FastCorrectorOptions` 核心数据结构，解除隐式直出字段依赖

**⚠️ CRITICAL**: User Story 1 后续服务与会话清理依赖本阶段对核心结构体的精简

- [x] T002 移除 `PinyinLatticeCell::autoResolvedSurface` 成员并简化 `effectiveSurface()` 为仅判断 `manualOverride > originalToken`（同步更新相关注释） in `babel/src/fastpath/PinyinLattice.h`
- [x] T003 移除 `FastCorrectorOptions::autoResolveUnambiguous` 字段与 `buildLatticeCell` 的 `allowAutoResolve` 形参声明（同步更新类注释） in `babel/src/fastpath/FastCorrector.h`

**Checkpoint**: 格位与快流选项数据结构完成减法重构，可开始按用户故事推进

---

## Phase 3: User Story 1 - 移除全部空格与标点隐式直出，保持纯分词语义 (Priority: P1) 🎯 MVP

**Goal**: 彻底移除快流零歧义自动直出逻辑、`SessionController` 属性及持久化联动、`SettingsPanel.qml` 对应 UI 开关，确保空格与标点始终仅作纯分词，不再发生隐式汉字替换。

**Independent Test**: 开启国罗+形码辅助或小鹤音形后，输入 `"ip "`、`"jey "`、`"jey,"` 与 `"ip dizhi "`，验证快流输出、工作台预览与慢流输入一律保留原始字母与标点，且设置面板无“无歧义编码自动转写”开关。

### Implementation for User Story 1

- [x] T004 [US1] 移除 `FastCorrector::buildLatticeCell` 中的 `autoResolvedSurface` 赋值逻辑与 `FastCorrector::buildLattice` 中的 `allowAutoResolve` 计算及传参 in `babel/src/fastpath/FastCorrector.cpp`
- [x] T005 [P] [US1] 移除 `autoResolveUnambiguousEnabled` `Q_PROPERTY`、getter/setter 声明及私有成员 `m_autoResolveUnambiguousEnabled` / `m_autoResolveUserTouched` in `babel/src/session/SessionController.h`
- [x] T006 [US1] 移除 `SessionController` 中 `autoResolveUnambiguous` 的 QSettings 读写、`applyInputSchemeOptionsToCorrector()` 赋值、开启小鹤/国罗时的联动置位及 `setAutoResolveUnambiguousEnabled` 实现（依赖 T003, T005） in `babel/src/session/SessionController.cpp`
- [x] T007 [P] [US1] 删除“无歧义编码自动转写”开关 `Row` UI 组件 in `babel/content/SettingsPanel.qml`

### Tests for User Story 1

- [x] T008 [P] [US1] 更新单测移除 `autoResolveUnambiguous` 与 `autoResolvedSurface` 断言，验证国罗/小鹤在空格及标点后保持原始文本且 `candidates[0]` 排序和形码消歧精确命中 in `tests/fastpath/FastCorrectorTest.cpp`
- [x] T009 [P] [US1] 更新真实 8105/Top 10 万词库性能测试移除 `autoResolveUnambiguous` / `autoResolvedSurface` 断言，验证按需词尾形码过滤 `< 2ms`、候选首位命中且空格后保持原词 in `tests/fastpath/FastCorrectorRealDictionaryPerformanceTest.cpp`
- [x] T010 [US1] 更新方案持久化与工作台预览测试，移除 `autoResolveUnambiguousEnabled` 断言并验证 `"jey "`、`"ip "` 在空格后保持原文 in `tests/session/SessionControllerTest.cpp`

**Checkpoint**: User Story 1 可独立编译并通过快流与设置相关单测（MVP 完成）

---

## Phase 4: User Story 2 - 按 Tab 键确认当前页第 1 个候选（等同于按数字 1） (Priority: P1)

**Goal**: 在 IMKit 会话与 QML 主工作台输入框统一支持按 `Tab` 键（无 Shift/系统修饰键且候选栏可见时）调用 `selectCandidate(1)` 确认当前页第 1 个候选，统一适用于英文、全拼、国罗与小鹤，且不自动追加空格。

**Independent Test**: 在 IMKit `handleImeKeyDown` 与 QML 工作台输入英文前缀、全拼、国罗、小鹤编码并按 `Tab`，验证第 1 候选写入 `manualOverride`、候选栏收起、草稿末尾不加空格、翻页后选中第 2 页第 1 项，且工作台输入框保持焦点。

### Implementation for User Story 2

- [x] T011 [US2] 在 `SessionController::handleImeKeyDown` 非空组字态分支新增 `keyCode == 48`（`Tab`）处理：无 `kShiftMask` (`1 << 17`) 且 `activeCandidateCell() != nullptr` 时调用 `selectCandidate(1)` 并返回 `buildImePreeditResponse()` in `babel/src/session/SessionController.cpp`
- [x] T012 [P] [US2] 在主编辑区 `Keys.onPressed` 的 `SessionController.currentCandidates.length > 0 && event.modifiers === Qt.NoModifier` 分支中拦截 `Qt.Key_Tab`（设置 `event.accepted = true` 并调用 `SessionController.selectCandidate(1)`） in `babel/content/Main.qml`

### Tests for User Story 2

- [x] T013 [US2] 新增 IMKit `Tab` 选第 1 候选单元测试（覆盖全拼、英文前缀、国罗、小鹤、翻页后按 `Tab` 选当前页第 1 项、且草稿不追加空格） in `tests/session/SessionControllerTest.cpp`

**Checkpoint**: User Story 2（IMKit 与工作台首项确认）可独立编译并验证通过

---

## Phase 5: User Story 3 - Tab 键空闲透传、无候选无操作与 Shift+Tab 保护 (Priority: P2)

**Goal**: 确保 `Tab` 键仅在“预编辑态 + 无 Shift + 有候选”时触发选词，空闲态透传宿主应用、预编辑无候选或已 `Esc` 收起态仅消费不改写、`Shift+Tab` 不误触发选第 1 候选。

**Independent Test**: 调用 `handleImeKeyDown(48, "", modifiers)` 分别验证空闲态 `consumed == false`、`Esc` 收起后或零命中无候选时保持原文无操作、以及 `modifiers = 1 << 17`（`Shift+Tab`）时不触发 `selectCandidate(1)`。

### Verification & Tests for User Story 3

- [x] T014 [US3] 在 `SessionController::handleImeKeyDown` 中复核 `Tab` 边界条件（空组字态返回 `consumed = false`、预编辑无候选或 `activeCandidateCell() == nullptr` 仅消费返回预编辑、`modifiers & (1 << 17)` 不触发选词） in `babel/src/session/SessionController.cpp`
- [x] T015 [US3] 新增 `Tab` 边界行为单元测试（空闲态透传 `consumed == false`、`Esc` 收起后按 `Tab` 无操作、零命中无候选按 `Tab` 无操作、`Shift+Tab` 不触发选词） in `tests/session/SessionControllerTest.cpp`

**Checkpoint**: 全部 3 个用户故事的正常流与边界流全部通过独立测试

---

## Phase 6: Polish & Cross-Cutting Concerns（文档同步与全量回归）

**Purpose**: 同步用户文档说明并执行全量编译与 CTest 验证

- [x] T016 [P] 同步更新功能亮点与快捷键交互说明（移除“无歧义编码自动转写”，说明空格仅分隔、按 `Tab` 等效于按 `1` 确认首项） in `README.md`
- [x] T017 全仓检索确认已无残留 `autoResolveUnambiguous` / `autoResolvedSurface` / `allowAutoResolve` 引用，并执行全量构建与测试验证（`cmake --build build -j && ctest --test-dir build --output-on-failure`）

---

## Dependencies & Execution Order

### Phase Dependencies

- **Phase 1 (Setup)**: 无前置依赖，立即执行。
- **Phase 2 (Foundational)**: 依赖 Phase 1；完成核心头文件简化后阻塞 Phase 3。
- **Phase 3 (US1)**: 依赖 Phase 2；完成后即可达成“纯分词无隐式直出”的 MVP。
- **Phase 4 (US2)**: 代码逻辑可与 Phase 3 独立推进，但 `SessionController.cpp` 与 `SessionControllerTest.cpp` 存在同文件改动，按序在 Phase 3 之后执行（`Main.qml` 可与 `SessionController.cpp` 并行）。
- **Phase 5 (US3)**: 紧接 Phase 4 的 `handleImeKeyDown` 实现复核并补充边界用例。
- **Phase 6 (Polish)**: 依赖 Phase 3–5 全部完成。

### Parallel Opportunities

- Phase 3 内部：`T005`（`SessionController.h`）、`T007`（`SettingsPanel.qml`）可与 `T004`（`FastCorrector.cpp`）并行；`T008` 与 `T009` 可并行更新。
- Phase 4 内部：`T012`（`Main.qml`）可与 `T011`（`SessionController.cpp`）并行实施。
- Phase 6 内部：`T016`（`README.md`）可独立更新后再跑 `T017` 全量回归。

---

## Implementation Strategy

### MVP First（先交付 User Story 1）

1. 完成 Phase 1 + Phase 2（核对环境并精简 `PinyinLatticeCell` / `FastCorrectorOptions`）。
2. 完成 Phase 3（移除全部 `autoResolve*` 逻辑、UI 开关与旧断言），立即运行 `FastCorrectorTest` 与 `SessionControllerTest` 验证空格纯分词与 `"ip "` 原词保留。

### Incremental Delivery

1. Phase 3 完成后交付干净的“零隐式直出”基线。
2. Phase 4 增量交付 IMKit 与 QML 工作台 `Tab` 首项确认。
3. Phase 5 锁死空闲透传、无候选保护与 `Shift+Tab` 边界测试。
4. Phase 6 更新 `README.md` 并执行 `ctest --test-dir build --output-on-failure` 全量验收。
