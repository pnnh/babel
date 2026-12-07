---
description: "023-english-primary-slowpath 实现任务清单"
---

# Tasks: 英文主输出、中文次核对与慢流协作式取消

**Input**: Design documents from `/specs/023-english-primary-slowpath/`

**Prerequisites**: `plan.md`、`spec.md`、`research.md`、`data-model.md`、`quickstart.md`

**Tests**: 按宪章原则 VI 及 `plan.md` 阶段 1–3 要求，更新并补充 `LlmEngineGenerateTest`（含真实 3B/7B 英文纠错与全档位核对验证、取消令牌验证）、`DebounceSchedulerTest` 与 `SessionControllerTest`。

**语言（宪章《语言与文档规范》）**：任务描述 MUST 使用简体中文；文件路径、符号名、命令可保留英文。

**Organization**: 任务按基础架构前置与用户故事（US1 → US2 → US3）分组，支持独立实施与验证。

## Format: `[ID] [P?] [Story] Description`

- **[P]**: 可并行执行（涉及不同文件且无未完成前置依赖）
- **[Story]**: 任务所属用户故事（`[US1]`、`[US2]`、`[US3]`；Setup/Foundational/Polish 不标 Story）

---

## Phase 1: Setup（构建与模型基线核对）

**Purpose**: 确认本地构建及可用 3B/7B 测试模型路径可用

- [x] T001 核对本地 CMake (`build/macos`)、Swift 6 IMKit 构建脚本及本地可用 Qwen2.5 3B/7B 模型路径基线 in `specs/023-english-primary-slowpath/research.md`

---

## Phase 2: Foundational（引擎签名扩展与调度器重置前置）

**Purpose**: 更新分隔符常量、引擎线程互斥与可选取消令牌签名，并为防抖调度器补充会话重置接口

**⚠️ CRITICAL**: 后续英文主输出提示词、全档位支持与取消保护均基于本阶段接口

- [x] T002 将 `kLearningTipSeparator` 更新为 `"<<<ZH_GLOSS>>>"`，在 `LlmEngine` 增加 `mutable std::mutex m_generateMutex` 并为 `generate()` 增加可选 `const std::atomic<bool> *cancelFlag = nullptr` 参数 in `babel/src/slowpath/LlmEngine.h`
- [x] T003 [P] 在 `DebounceScheduler` 新增 `reset()` 接口声明并实现清空 `m_pendingInput`、`m_timerArmed = false` 与回归 `Idle` 状态（保留 `m_generationInFlight` 待回调归位） in `babel/src/slowpath/DebounceScheduler.h` and `babel/src/slowpath/DebounceScheduler.cpp`
- [x] T004 [P] 新增 `DebounceScheduler::reset()` 状态机行为单元测试（验证 `Debouncing`/`Stale` 挂起态清空及不丢失 `m_generationInFlight` 保护） in `tests/slowpath/DebounceSchedulerTest.cpp`

**Checkpoint**: 底层慢流引擎契约与调度器重置能力就绪

---

## Phase 3: User Story 1 - 慢流 AI 主输出完整地道英文整句，全档位支持中文语义核对 (Priority: P1) 🎯 MVP

**Goal**: 重构 `LlmEngine::generate` 为两套无矛盾系统提示词与 3 场景 few-shot 示例，主输出改为完整地道纠错英文整句，次要提示改为简短简体中文核对句且对 Low(3B)/Medium(7B)/High(14B) 全档位生效，并同步工作台与设置页文案。

**Independent Test**: 使用 3B 与 7B 模型运行 `LlmEngineGenerateTest`，验证英文错句、中英混杂句、拼音/中文句的主输出均为完整地道英文整句、全档位可生成 `<<<ZH_GLOSS>>>` 中文核对句且无分隔符泄漏；并在 `SessionController` 验证全档位 `wantLearningTip = m_learningTipEnabled`。

### Implementation for User Story 1

- [x] T005 [US1] 重构 `LlmEngine::generate` 使用独立的 `kEnglishOnlySystemPrompt` 与 `kEnglishWithZhGlossSystemPrompt`（含中英混杂、纯中文/拼音、英文小错纠错 3 条 few-shot 示例，并加 `m_generateMutex` 锁护单 `llama_context`）（依赖 T002） in `babel/src/slowpath/LlmEngine.cpp`
- [x] T006 [P] [US1] 在 `SessionController::onSlowPathTriggered` 移除 `Medium/High` 档位过滤改为 `wantLearningTip = m_learningTipEnabled`，并同步解析新分隔符注释 in `babel/src/session/SessionController.cpp`
- [x] T007 [P] [US1] 将慢流主预览标题更新为 `"慢流 AI 标准英文译写"`、未加载提示更新为英文主语义，并更新 `SettingsPanel.qml` 开关文案为 `"中文核对提示（默认开启）"` in `babel/content/Main.qml` and `babel/content/SettingsPanel.qml`
- [x] T008 [P] [US1] 复核并更新 `CandidatePanel.swift` 副行文案/注释说明，确保中文核对句展示清晰无误导性提示 in `macos/BabelInputMethod/CandidatePanel.swift`

### Tests for User Story 1

- [x] T009 [US1] 重写 `LlmEngineGenerateTest` 断言为校验英文主输出完整性（含冠词/时态纠错 `"I want to develop an system level Input Method Project."` 保留完整主谓宾、无 `"<<<ZH_GLOSS>>>"` 泄漏）及 3B/7B 双段输出校验（依赖 T005） in `tests/slowpath/LlmEngineGenerateTest.cpp`
- [x] T010 [P] [US1] 更新 `SessionControllerTest` 原学习提示相关注释与断言，确认 `learningTipEnabled` 在全档位下读写与 `confirmWorkbench()` 清空行为正常（依赖 T006） in `tests/session/SessionControllerTest.cpp`
- [x] T011 [US1] 执行 `LlmEngineGenerateTest` 针对本地 3B/7B 真实模型实测并复核生成质量（依赖 T009）

**Checkpoint**: User Story 1 可独立交付“英文主输出 + 全档位中文核对”核心能力（MVP 完成）

---

## Phase 4: User Story 2 - 默认 Enter 提交英文，Alt/Option+Enter 提交中文核对句 (Priority: P1)

**Goal**: 实现工作台与系统输入法双端 `Enter` 提交英文主输出、`Alt+Enter`（macOS 为 `Option+Enter`）提交中文核对句，未就绪或空副输出时安全回退快流，且空闲态 `Option+Enter` 透传宿主应用。

**Independent Test**: 分别测试 `Ready`、`Debouncing`/`Generating` 与模型不可用状态下的 `Enter` / `Alt+Enter`（`confirmWorkbench(false/true)` 与 `handleImeKeyEvent`/`handleImeKeyDown`），验证输出文本与空闲态透传。

### Implementation for User Story 2

- [x] T012 [US2] 扩展 `SessionController::confirmWorkbench(bool commitSecondaryChinese = false)` 与内部 `resolveCurrentImePreviewText(bool commitSecondaryChinese = false)`（`Ready` 且目标结果非空提交对应语言，否则安全回退快流或原输入，绝不提交空串） in `babel/src/session/SessionController.h` and `babel/src/session/SessionController.cpp`
- [x] T013 [US2] 在 `SessionController::handleImeKeyEvent` 中放行预编辑态的 `ImeModifier::Alt` + `ImeKey::Enter`（无 `Control`/`Meta`）提交中文核对句，普通 `Enter` 提交英文主句，空闲态一律 `consumed = false`（依赖 T012） in `babel/src/session/SessionController.cpp`
- [x] T014 [P] [US2] 在 `BabelInputController.handle(_:client:)` 修饰键白名单中补充预编辑态下仅含 `.option` 的 `Return`/`KeypadEnter`（`keyCode == 36 || keyCode == 76`）放行给后端 in `macos/BabelInputMethod/BabelInputController.swift`
- [x] T015 [P] [US2] 在 `Main.qml` 的 `Keys.onPressed`（`Enter`/`Return` 检测 `Qt.AltModifier`）传递 `commitSecondaryChinese`，并同步界面副标题操作说明为 `"Enter 提交英文 · Alt+Enter 提交中文"`（依赖 T012） in `babel/content/Main.qml`

### Tests for User Story 2

- [x] T016 [US2] 新增 `Enter` 提交英文、`Alt/Option+Enter` 提交中文、`Ready` 缺失次提示回退快流、未就绪回退快流及空闲态 `Option+Enter` 透传单元测试（依赖 T013） in `tests/session/SessionControllerTest.cpp`

**Checkpoint**: User Story 1 与 2 完成“英文输出 + 双键差异化提交”完整交互闭环

---

## Phase 5: User Story 3 - 慢流推理协作式取消与过期结果防污染 (Priority: P2)

**Goal**: 在 `LlmEngine` token 循环中实时响应 `cancelFlag` 提前中止旧推理；在 `SessionController` 维护世代号 `m_slowPathGenerationSeq` 与 `m_activeSlowPathCancel`，在新输入、重置或提交时取消旧任务并严格丢弃过期结果。

**Independent Test**: 对 `LlmEngine::generate` 传入预置位与异步置位的 `cancelFlag` 验证提前终止返回空串；在 `SessionController` 验证提交/重置/续打后旧后台回调不再污染当前状态且调度器完成标记正常归位。

### Implementation & Tests for User Story 3

- [x] T017 [US3] 在 `LlmEngine::generate` 的 `llama_decode` 前与每次 token 采样循环头部检查 `cancelFlag` 置位立即中止释放 `llama_sampler` 并返回空串（依赖 T002, T005） in `babel/src/slowpath/LlmEngine.cpp`
- [x] T018 [US3] 在 `SessionController` 增设 `m_slowPathGenerationSeq`、`m_activeSlowPathCancel` 与 `cancelInFlightSlowPath()`，在 `refreshNormalizedAndSlowPath()`（新文本变更）、`resetSessionData()`、`resetImeSession()`、`confirmWorkbench()` 与模型热切换时取消旧任务并调用 `m_debounceScheduler->reset()`，并在后台回调写回主线程前校验世代号与取消标志（依赖 T003, T012, T017） in `babel/src/session/SessionController.h` and `babel/src/session/SessionController.cpp`
- [x] T019 [P] [US3] 新增 `LlmEngine::generate` `cancelFlag` 提前中止返回空串且后续正常请求仍可顺利生成的单元测试（依赖 T017） in `tests/slowpath/LlmEngineGenerateTest.cpp`
- [x] T020 [US3] 新增会话重置/提交/新输入取消在飞慢流后防旧回调覆盖并可连续继续触发新慢流的单元测试（依赖 T018） in `tests/session/SessionControllerTest.cpp`

**Checkpoint**: 慢流单上下文线程安全、实时打断与零旧结果污染机制验证通过

---

## Phase 6: Polish & Cross-Cutting Concerns（文档同步、IMKit 构建与全量回归）

**Purpose**: 同步项目文档定位与快捷键，执行全量 CTest 与 macOS IMKit Swift 6 编译验证

- [x] T021 [P] 同步更新项目背景简介（以地道英文输出为主、中文核对提示为辅）、AI 慢流特性与快捷键速查表（`Enter` 提交英文、`Option/Alt+Enter` 提交中文） in `README.md`
- [x] T022 执行全量 CMake 构建与 CTest 回归验证（`cmake --build build/macos --config Debug -j && ctest --test-dir build/macos -C Debug --output-on-failure`）
- [x] T023 执行 macOS IMKit Swift 客户端编译校验（`bash macos/build_and_install_imk.sh`），确认 Swift 6 模式下零报错编译通过

---

## Dependencies & Execution Order

### Phase Dependencies

- **Phase 1 (Setup)**: 立即执行，核对工具链与真实模型基线。
- **Phase 2 (Foundational)**: 依赖 Phase 1；`T002`、`T003`、`T004` 可并行推进。
- **Phase 3 (US1)**: 依赖 Phase 2 的 `T002`；`T006`/`T007`/`T008` 可与 `T005` 并行，全部完成后用 `T011` 验证真实模型效果（MVP）。
- **Phase 4 (US2)**: 依赖 Phase 3 的 `SessionController.cpp` 改动按序落地；`T014`（Swift）与 `T015`（QML）可与 `T013` 并行。
- **Phase 5 (US3)**: `T017`（引擎取消循环）依赖 `T005`；`T018`（会话取消协同）依赖 `T003`、`T012`、`T017`。
- **Phase 6 (Polish)**: 依赖 Phase 3–5 全部完成。

### Parallel Opportunities

- Phase 2 中 `T002`（`LlmEngine.h`）、`T003`（`DebounceScheduler`）、`T004`（`DebounceSchedulerTest`）可并行。
- Phase 3 中 `T007`（QML 文案）、`T008`（Swift 副标题注释）可与 `T005`（`LlmEngine.cpp`）并行。
- Phase 4 中 `T014`（Swift 白名单）与 `T015`（QML `Alt+Enter`）可并行。
- Phase 6 中 `T021`（`README.md`）可独立先行更新再运行 `T022` 与 `T023`。

---

## Implementation Strategy

### Incremental Delivery

1. 完成 Phase 2 + Phase 3（MVP），即刻在本地 3B/7B 模型验证“完整英文输出 + 全档位中文核对”，确保提示词稳定不漏主句。
2. 随后推进 Phase 4（双键差异化提交 `Enter` / `Alt+Enter`）与 Phase 5（协作式取消与版本号防覆盖），为后续二期按需教学提示（🎓）打好不阻塞单上下文的底座。
3. 最后完成 Phase 6 文档更新与全量编译、CTest、Swift 6 回归。
