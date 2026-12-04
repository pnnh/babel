# Tasks: 移除实验性投机解码加速、草稿模型与禁用字符黑名单机制

**Input**: Design documents from `/specs/014-remove-speculative-decoding/`
**Prerequisites**: [plan.md](file:///Users/Larry/Projects/pnnh/babel/specs/014-remove-speculative-decoding/plan.md) (required), [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/014-remove-speculative-decoding/spec.md) (required), [research.md](file:///Users/Larry/Projects/pnnh/babel/specs/014-remove-speculative-decoding/research.md), [data-model.md](file:///Users/Larry/Projects/pnnh/babel/specs/014-remove-speculative-decoding/data-model.md), [slowpath-and-settings-removal-delta.md](file:///Users/Larry/Projects/pnnh/babel/specs/014-remove-speculative-decoding/contracts/slowpath-and-settings-removal-delta.md), [quickstart.md](file:///Users/Larry/Projects/pnnh/babel/specs/014-remove-speculative-decoding/quickstart.md)

**Tests**: 按 [plan.md](file:///Users/Larry/Projects/pnnh/babel/specs/014-remove-speculative-decoding/plan.md) Constitution VI（预授权质量基线）及 `FR-007` 纳入对应测试清理与回归保护任务，确保全量编译与 100% CTest 通过。

**语言（宪章《语言与文档规范》）**：任务描述 MUST 使用简体中文；文件路径、符号名、命令可保留英文。

## Format: `[ID] [P?] [Story] Description`

- **[P]**: 可并行执行（涉及不同文件，对未完成前置任务无强依赖）
- **[Story]**: 仅用户故事阶段任务标注归属（`[US1]`、`[US2]`、`[US3]`）
- 所有任务均包含精确的仓库相对文件路径

---

## Phase 1: Setup（废弃符号基线盘点）

**Purpose**: 锁定仓库中所有与投机解码、草稿模型及 `ForbiddenTokenMask` 相关的符号引用，防止删减遗漏

- [X] T001 核查仓库中对 `speculative`、`DraftCandidate`、`RecommendedDraftModelProfile`、`pairedDraftCandidate`、`classifyDraftCandidateByFileName`、`recommendedDraftProfiles`、`ForbiddenTokenMask`、`m_draftModel` 与 `m_forbiddenTokenMask` 的全部引用基线（范围覆盖 `babel/src/`、`babel/content/` 与 `tests/`）

---

## Phase 2: Foundational（慢流核心引擎与目录接口精简）

**Purpose**: 清理慢流模型管理及推理引擎底层的草稿配对、`ForbiddenTokenMask` 与双模型推理路径

**⚠️ CRITICAL**: 上层 `SessionController`、`SettingsPanel.qml` 及全部慢流/会话测试均依赖本阶段提供的干净单模型接口，MUST 优先完成

- [X] T002 [P] 精简 `babel/src/slowpath/ModelCatalog.h` 与 `babel/src/slowpath/ModelCatalog.cpp`：删除 `ModelDescriptor::DraftCandidate`、`RecommendedDraftModelProfile`、`classifyDraftCandidateByFileName()`、`recommendedDraftProfiles()` 与 `pairedDraftCandidate()`；完整保留 `scan()`、`recommendedProfiles()`、`classifyTierByFileName()` 与 `tierDebounceWindow()`
- [X] T003 [P] 精简 `babel/src/slowpath/LlmEngine.h` 与 `babel/src/slowpath/LlmEngine.cpp`：将构造函数收窄为单参数 `LlmEngine(std::filesystem::path modelPath)`；删除 `ForbiddenTokenMask`、`makeSingleTokenBatch()`、`m_draftModelPath`/`m_draftModelAvailable`/`m_draftModel`/`m_draftCtx`/`m_forbiddenTokenMask`/`m_draftForbiddenTokenMask`、草稿模型加载/释放及投机解码四步推测与 KV cache 回滚分支；单模型自回归采样回归原生 `llama_sampler_chain`（`llama_sampler_init_temp(0.3f)` + `llama_sampler_init_dist(0)` + `llama_sampler_sample()`）

**Checkpoint**: 慢流底层核心引擎已完全回归纯单模型架构

---

## Phase 3: User Story 1 - 移除设置界面的投机解码开关与草稿模型指引 (Priority: P1) 🎯 MVP

**Goal**: 移除设置面板中“草稿模型推荐规格”、投机解码实验开关与状态提示文案绑定，完整保留主模型管理与学习提示开关体验。

**Independent Test**: 打开设置界面（或审阅 `SettingsPanel.qml` 与 `SessionController` 属性绑定），确认不包含投机解码开关、草稿推荐列表及草稿状态提示，且点选切换主模型与学习提示开关均可正常工作。

### Implementation for User Story 1

- [X] T004 [US1] 精简 `babel/src/session/SessionController.h` 与 `babel/src/session/SessionController.cpp` 的设置界面契约：删除 `recommendedDraftProfiles`、`speculativeDecodingNoticeText` 与 `speculativeDecodingEnabled` 三个 `Q_PROPERTY`、对应读写函数、通知信号、私有成员变量及 `updateSpeculativeDecodingNoticeText()`
- [X] T005 [P] [US1] 精简 `babel/content/SettingsPanel.qml`：移除“草稿模型（投机解码加速，可选）”标题、`recommendedDraftProfiles` `Repeater`、自动识别说明文本、“投机解码加速（实验性，默认关闭）”滑块开关行以及 `speculativeDecodingNoticeText` 提示块，保留主模型三档推荐、学习提示开关、本地模型列表与 GPLv3 声明

**Checkpoint**: User Story 1 设置面板已精简完成且界面绑定零废弃属性引用

---

## Phase 4: User Story 2 - 慢流推理回归单一目标模型路径并清理禁用字符黑名单 (Priority: P1)

**Goal**: 移除 `SessionController` 启动和热切换流程中的草稿模型查表配对，令慢流推理在任意档位均仅加载单个目标模型并运行原生轻量级采样链路。

**Independent Test**: 在低/中/高配模型下执行启动和热切换并运行 `LlmEngineGenerateTest`，确认仅加载 1 个主模型、不扫描/挂载草稿模型、不执行全词表禁用字符扫描且标准中文译写与中/高配学习提示产出正常。

### Implementation for User Story 2

- [X] T006 [US2] 精简 `babel/src/session/SessionController.cpp` 的模型启动加载与热切换链路：删除 `lookupPairedDraftModelPath()` 与 `pairedDraftModelPathForTier()`；`bootstrapPlatformDefaults()` 与 `switchModel()` 改为单参数构造 `LlmEngine(path)`，移除后台线程草稿查表逻辑并保持热切换级联回退、档位防抖调整与学习提示判断原样
- [X] T007 [P] [US2] 更新 `tests/slowpath/LlmEngineGenerateTest.cpp`：删除 5 个草稿模型投机解码对比/降级用例、`findRealDraftModelFile()` 以及 3 个仅验证 `ForbiddenTokenMask` 屏蔽 `⟦`/`⟧`/`|` 与语法梗阻的旧用例；更新 `GenerateAcceptsStructuredAnnotationTextWithoutSignatureChange` 为纯混合文本单参数生成验证，保留基础生成、多轮重复调用防 KV 崩溃、合法混排及学习提示回归测试

**Checkpoint**: User Story 1 与 User Story 2 全部达成，慢流已彻底收敛为单一目标模型原生采样

---

## Phase 5: User Story 3 - 保持模型目录宽容度与既有双端功能零退化 (Priority: P2)

**Goal**: 清理过时目录配对与会话开关测试，验证磁盘遗留小模型文件静默兼容，并保障工作台、模型热切换、防抖与学习提示回归 100% 稳定。

**Independent Test**: 运行更新后的 `ModelCatalogTest` 与 `SessionControllerTest`（连同既有 `fastpath`/`ipc` 套件），验证遗留 `.gguf` 文件兼容、三档防抖窗口切换、热切换回退及 `013` 双端混输零退化。

### Implementation for User Story 3

- [X] T008 [P] [US3] 更新 `tests/slowpath/ModelCatalogTest.cpp`：删除 4 个草稿模型识别/推荐/配对测试用例（`ClassifyDraftCandidate*`、`RecommendedDraftProfiles*`、`PairedDraftCandidate*`），完整保留 7 个主模型目录扫描（含多 `.gguf` 宽容度）、GGUF 魔数校验、三档推荐、档位识别与防抖时长映射用例
- [X] T009 [P] [US3] 更新 `tests/session/SessionControllerTest.cpp`：删除 7 个投机解码开关/提示/草稿重匹配测试用例及 `isolatedSpeculativeTestModelDirectoryFor()`/`realLoadableLowTierModelPathForSymlink()` 辅助函数，完整保留模型热切换、失败自动回退、中/高配防抖时长动态调整、学习提示与 `013` 全部工作台测试

**Checkpoint**: 全部 3 个用户故事及对应测试套件全部清理完成

---

## Phase 6: Polish & Cross-Cutting Concerns（全量编译、零残留核查与端到端回归）

**Purpose**: 确保全工程编译通过、零废弃符号残留且双端验收零退化

- [X] T010 执行全量编译与回归测试 `cmake build/macos && cmake --build build/macos --parallel 8 && ctest --test-dir build/macos -C Debug --output-on-failure`，确认全目标编译成功且 100% CTest 通过
- [X] T011 运行 `specs/014-remove-speculative-decoding/quickstart.md` 中的废弃符号全仓检索命令，验证 `speculative`/`DraftCandidate`/`RecommendedDraftModelProfile`/`pairedDraftCandidate`/`classifyDraftCandidateByFileName`/`recommendedDraftProfiles`/`ForbiddenTokenMask`/`m_draftModel`/`m_forbiddenTokenMask` 残留为 0
- [X] T012 对照 `specs/014-remove-speculative-decoding/quickstart.md` 与 `spec.md` `SC-001`–`SC-004` 核查设置界面、单模型加载、目录宽容度及双端混输功能零退化

---

## Dependencies & Execution Order

### Phase Dependencies

- **Setup (Phase 1)**: 无前置依赖 — 立即核查引用基线
- **Foundational (Phase 2)**: 依赖 Phase 1 完成 — **阻塞全部用户故事（US1–US3）**
- **User Story 1 (Phase 3 - P1)**: 依赖 `T002`/`T003` 完成
- **User Story 2 (Phase 4 - P1)**: 依赖 `T002`/`T003`；其中 `T006` 同在 `SessionController.cpp` 修改，应在 `T004` 后或与 `T004` 按序合入
- **User Story 3 (Phase 5 - P2)**: 依赖 `T002`/`T004`/`T006`
- **Polish (Phase 6)**: 依赖 Phase 3–5 全部完成

### Parallel Opportunities

- **Phase 2 并行**: `T002`（`ModelCatalog.{h,cpp}`）与 `T003`（`LlmEngine.{h,cpp}`）可同时并行修改；
- **Phase 3–5 跨文件并行**: `T005`（`SettingsPanel.qml`）、`T007`（`LlmEngineGenerateTest.cpp`）、`T008`（`ModelCatalogTest.cpp`）、`T009`（`SessionControllerTest.cpp`）均彼此文件隔离，在 Foundational（`T002`、`T003`）与 `SessionController` 接口定型（`T004`/`T006`）后可并行推进。

---

## Parallel Example: Foundational & Test Updates

```bash
# Phase 2 基础设施层可同时启动 2 个并行任务：
Task: "T002 [P] 精简 ModelCatalog.{h,cpp} 移除草稿枚举与配对表"
Task: "T003 [P] 精简 LlmEngine.{h,cpp} 回归单模型构造与原生 llama_sampler_chain"

# Phase 4-5 测试套件可在接口确定后并行清理更新：
Task: "T007 [P] [US2] 更新 tests/slowpath/LlmEngineGenerateTest.cpp"
Task: "T008 [P] [US3] 更新 tests/slowpath/ModelCatalogTest.cpp"
Task: "T009 [P] [US3] 更新 tests/session/SessionControllerTest.cpp"
```

---

## Implementation Strategy

### MVP First（User Story 1 + 2 同步精简）

1. 完成 **Phase 1（T001）** 引用基线核查与 **Phase 2（T002–T003）** 底层精简；
2. 完成 **Phase 3（US1：T004–T005）** 移除设置面板投机解码 UI 与属性；
3. 完成 **Phase 4（US2：T006–T007）** 收敛 `SessionController` 单模型加载链路并回归验证单模型生成。

### Incremental Delivery

1. Setup + Foundational → `ModelCatalog` 与 `LlmEngine` 单模型契约成型；
2. US1 → 设置面板清爽无草稿/开关绑定；
3. US2 → 推理链路回归单一模型原生采样；
4. US3 + Polish → 目录兼容与全量 CTest 100% 通过且零残留。

---

## Notes

- 所有 `[P]` 任务均基于文件路径隔离标注；同文件操作（如 `SessionController.cpp` 的 `T004` 与 `T006`）严格串行编号。
- 实施阶段禁止自动删除用户本地磁盘中遗留的任何 `.gguf` 文件。
