# Tasks: 慢流两档精简、OpenAI 兼容远端后端与紧凑歧义参考表自动消歧

**Input**: Design documents from [specs/027-compact-gloss-and-openai-slowpath/](file:///Users/Larry/Projects/pnnh/babel/specs/027-compact-gloss-and-openai-slowpath/)  
**Prerequisites**: [plan.md](file:///Users/Larry/Projects/pnnh/babel/specs/027-compact-gloss-and-openai-slowpath/plan.md), [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/027-compact-gloss-and-openai-slowpath/spec.md), [research.md](file:///Users/Larry/Projects/pnnh/babel/specs/027-compact-gloss-and-openai-slowpath/research.md), [data-model.md](file:///Users/Larry/Projects/pnnh/babel/specs/027-compact-gloss-and-openai-slowpath/data-model.md), [slowpath-backend-and-prompt-contract.md](file:///Users/Larry/Projects/pnnh/babel/specs/027-compact-gloss-and-openai-slowpath/contracts/slowpath-backend-and-prompt-contract.md), [quickstart.md](file:///Users/Larry/Projects/pnnh/babel/specs/027-compact-gloss-and-openai-slowpath/quickstart.md)

**语言（宪章《语言与文档规范》）**：全部任务描述使用简体中文；文件路径、符号名、命令可保留英文。

---

## Phase 1: Setup（构建与共享前置）

**Purpose**: 确认构建配置满足新增慢流后端与网络依赖要求

- [X] T001 核查并确认 [babel/src/CMakeLists.txt](file:///Users/Larry/Projects/pnnh/babel/babel/src/CMakeLists.txt) 中 `babel_core` 已显式链接 `Qt6::Network` 且自动递归收录 `babel/src/slowpath/` 下新增 `.cpp` 文件

---

## Phase 2: Foundational（跨故事阻塞前置基础设施）

**Purpose**: 抽离统一的慢流后端抽象与共享提示词构建函数，供所有用户故事复用

**⚠️ CRITICAL**: 所有用户故事实施前必须先完成本阶段

- [X] T002 新增 [babel/src/slowpath/SlowPathBackend.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/slowpath/SlowPathBackend.h)，定义 `SlowPathProvider`（`Local`/`Remote` 及字符串互转）、共享慢流提示词构建助手（含紧凑歧义参考表非穷举规则与 `<<<ZH_GLOSS>>>` 约定，以及教学提示 Prompt）与纯虚接口 `SlowPathBackend`（`isAvailable()`、`generate()`、`generateTeachingTip()`）
- [X] T003 重构 [babel/src/slowpath/LlmEngine.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/slowpath/LlmEngine.h) 与 [babel/src/slowpath/LlmEngine.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/slowpath/LlmEngine.cpp)，使 `LlmEngine` 继承 `SlowPathBackend` 并改用 `SlowPathBackend.h` 中的共享提示词构建函数，保持既有 `modelAvailable()` 与 `llama.cpp` 推理兼容性（依赖 T002）

**Checkpoint**: 慢流后端抽象就绪，US1 / US2 / US3 可按优先级或并行推进

---

## Phase 3: User Story 1 - 整句模式「原句 + 紧凑歧义参考表」免选词自动消歧 (Priority: P1) 🎯 MVP

**Goal**: 保持 `空格 = 分词、保留原文` 不变，在整句模式发往慢流时附带极简行式 `歧义词参考：`，提升免手动选词时的上下文消歧准确率

**Independent Test**: 运行 [tests/fastpath/PinyinLatticeTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/fastpath/PinyinLatticeTest.cpp) 验证紧凑参考表剔除规则、`token(en)` 首位标注、`12/5/3` 自适应配额及格式紧凑性，并通过 [tests/session/SessionControllerTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/session/SessionControllerTest.cpp) 验证整句慢流收到预期输入

- [X] T004 [P] [US1] 在 [babel/src/fastpath/PinyinLattice.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/PinyinLattice.h) 与 [babel/src/fastpath/PinyinLattice.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/PinyinLattice.cpp) 新增 `AmbiguousTokenGloss`、`SlowPathPromptInput`（含 `formatForSlowPath()`）与 `PinyinLattice::toSlowPathPromptInput()`，实现未锁定歧义词过滤（跳过纯英文无重码/OOV/非字母/已锁定词元）、功能词撞码首项 `token(en)` 标注、自适应配额（单音节全拼或纯国罗单字 12、多字词/国罗后缀/小鹤 5、DP 切分 3）、同词面去重及无歧义直出纯净草稿
- [X] T005 [US1] 更新 [babel/src/session/SessionController.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.cpp) 中 `refreshNormalizedAndSlowPath()` 的整句慢流输入构造，将 `m_normalizedCandidate.lattice.toSlowPathPromptInput().formatForSlowPath()` 送入防抖调度与慢流后端，同时保持 `m_normalizedCandidate.content`（UI 展示与未就绪回退）及空格分词语义不变（依赖 T004）
- [X] T006 [P] [US1] 扩充 [tests/fastpath/PinyinLatticeTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/fastpath/PinyinLatticeTest.cpp)，新增单元测试覆盖纯英文与 OOV 剔除、手动锁定词剔除、功能词 `he(en)/...` 首位标注、`12/5/3` 自适应配额、跨方案同词面去重、无歧义纯草稿直出及相对 JSON 的紧凑度校验（依赖 T004）

**Checkpoint**: User Story 1 可独立编译、测试与验证通过（MVP 就绪）

---

## Phase 4: User Story 2 - OpenAI 兼容远端慢流推理后端（默认关闭思考过程） (Priority: P1)

**Goal**: 支持通过标准 `/v1/chat/completions` 对接 Ollama、llama-server、vLLM 等远端模型服务，默认关闭思考过程并剥离残留 `<think>` 标签，支持配置持久化、环境变量覆盖与协作式取消

**Independent Test**: 运行 [tests/slowpath/OpenAiCompatibleBackendTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/slowpath/OpenAiCompatibleBackendTest.cpp)（Mock HTTP 服务）与 [tests/session/SessionControllerTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/session/SessionControllerTest.cpp) 验证无本地 `.gguf` 时远端慢流与教学提示可用、`<think>` 剥离、400 回退重试、在飞取消及错误降级

- [X] T007 [P] [US2] 新增 [babel/src/slowpath/OpenAiCompatibleBackend.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/slowpath/OpenAiCompatibleBackend.h) 与 [babel/src/slowpath/OpenAiCompatibleBackend.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/slowpath/OpenAiCompatibleBackend.cpp)，实现 `RemoteSlowPathConfig`、URL 规范化、基于 `Qt6::Network` 的 `/v1/chat/completions` 请求（默认附带 `"reasoning_effort": "none"`，遇 HTTP 400 未知字段自动剔除重试 1 次）、`stripThinkingMarkup()` 剥离 `<think>...</think>` 与未闭合前导思考段、工作线程 25ms 轮询 `cancelFlag` 触发 `QNetworkReply::abort()` 及错误摘要记录（依赖 T002）
- [X] T008 [US2] 更新 [babel/src/session/SessionController.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.h) 与 [babel/src/session/SessionController.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.cpp)，改由 `std::shared_ptr<SlowPathBackend>` 驱动慢流，新增 `slowPathProvider`/`remoteBaseUrl`/`remoteModelName`/`remoteApiKey`/`remoteDebounceMs`/`remoteDisableThinking`/`remoteLastError` 属性及 `applyRemoteSlowPathConfig(...)`、接入 `QSettings` `[slowPath]` 持久化与 `BABEL_REMOTE_BASE_URL` / `BABEL_REMOTE_MODEL` / `BABEL_REMOTE_API_KEY` 环境变量覆盖、远端模式下无本地 `.gguf` 时 `modelAvailable == true`，并在切换提供方时热切防抖窗口与取消在飞请求（依赖 T003、T007）
- [X] T009 [US2] 更新 [babel/content/SettingsPanel.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/SettingsPanel.qml)，新增慢流推理提供方切换控件（`本地离线` / `远端 OpenAI 兼容`）与远端配置表单（Base URL、Model Name、API Key、防抖毫秒数、关闭思考开关、应用按钮与最近错误提示）（依赖 T008）
- [X] T010 [P] [US2] 新增 [tests/slowpath/OpenAiCompatibleBackendTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/slowpath/OpenAiCompatibleBackendTest.cpp)，使用 `QTcpServer` 构造本地 Mock OpenAI 服务，覆盖 URL 规范化、整句生成与 `<<<ZH_GLOSS>>>` 解析、教学提示生成、`<think>...</think>` 剥离、HTTP 400 回退重试、协作式取消中止与网络错误/超时安全降级（依赖 T007）
- [X] T011 [US2] 扩充 [tests/session/SessionControllerTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/session/SessionControllerTest.cpp)，覆盖远端提供方无本地 GGUF 时 `modelAvailable == true`、配置切换与持久化隔离、远端防抖窗口生效及整句慢流实际收到紧凑歧义参考表输入（依赖 T005、T008）

**Checkpoint**: User Story 1 与 User Story 2 均可独立运行并验证通过

---

## Phase 5: User Story 3 - 本地慢流模型三档收缩为两档（低 / 高） (Priority: P2)

**Goal**: 移除本地慢流 3B 档位与 `Medium` 枚举，将本地推荐与防抖体系收缩为 `Low(7B, 500ms)` 与 `High(14B, 800ms)` 两档，保留 `BABEL_MODEL_PATH` 与独立 `1.5B/0.5B` 候选重排

**Independent Test**: 运行 [tests/slowpath/ModelPathsTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/slowpath/ModelPathsTest.cpp)、[tests/slowpath/ModelCatalogTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/slowpath/ModelCatalogTest.cpp) 与 [tests/session/SessionControllerTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/session/SessionControllerTest.cpp) 验证两档推荐配置、7B 默认加载、500ms/800ms 防抖与 3B 降级分支移除

- [X] T012 [P] [US3] 更新 [babel/src/slowpath/ModelPaths.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/slowpath/ModelPaths.h) 与 [babel/src/slowpath/ModelPaths.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/slowpath/ModelPaths.cpp)，将本地慢流白名单收缩为 `kLowSlowPathModelFileName`（`qwen2.5-7b-instruct-q4_k_m.gguf`）与 `kHighSlowPathModelFileName`（`qwen2.5-14b-instruct-q4_k_m.gguf`），移除 3B 常量与 3B 回退分支，保持 `BABEL_MODEL_PATH` 与 `1.5B/0.5B` 重排路径不变
- [X] T013 [P] [US3] 更新 [babel/src/slowpath/ModelCatalog.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/slowpath/ModelCatalog.h) 与 [babel/src/slowpath/ModelCatalog.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/slowpath/ModelCatalog.cpp)，移除 `TierHint::Medium` / `RecommendedModelProfile::Tier::Medium` 与 3B 映射，`7B` 映射为 `Low`（防抖 `500 ms`），`14B/32B` 映射为 `High`（防抖 `800 ms`），`recommendedProfiles()` 仅返回低/高两档
- [X] T014 [US3] 更新 [babel/src/session/SessionController.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.h)、[babel/src/session/SessionController.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.cpp) 与 [babel/content/Main.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/Main.qml)（L755），适配两档枚举映射并移除 3B 低档教学提示降级提示（`isLowTierTeachingModel`）分支（依赖 T012、T013）
- [X] T015 [P] [US3] 更新 [tests/slowpath/ModelPathsTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/slowpath/ModelPathsTest.cpp)、[tests/slowpath/ModelCatalogTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/slowpath/ModelCatalogTest.cpp) 与 [tests/session/SessionControllerTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/session/SessionControllerTest.cpp) 中涉及旧三档（3B/Medium）的断言，覆盖新两档（Low=7B / High=14B）行为（依赖 T012、T013、T014）

**Checkpoint**: 全部用户故事（US1、US2、US3）均已完成并独立可测

---

## Phase 6: Polish & Cross-Cutting Concerns（收尾与全量验证）

**Purpose**: 跨故事集成回归验证与前端编译检查

- [X] T016 运行全量 CMake 编译、`ctest --test-dir build/macos -C Debug --output-on-failure` 回归套件及 macOS Swift 6 IMKit 前端编译检查，按 [quickstart.md](file:///Users/Larry/Projects/pnnh/babel/specs/027-compact-gloss-and-openai-slowpath/quickstart.md) 核验零回归

---

## Dependencies & Execution Order

### Phase Dependencies

- **Setup (Phase 1)**: 无依赖，可立即开始
- **Foundational (Phase 2)**: 依赖 Phase 1 完成，**阻塞**所有 User Story
- **User Stories (Phase 3–5)**:
  - **US1 (P1)**: 依赖 Phase 2，与 US2 / US3 无阻塞依赖（核心在快流词格）
  - **US2 (P1)**: 依赖 Phase 2；其 `T011` 集成验证建议在 `T005`（US1）之后执行
  - **US3 (P2)**: 依赖 Phase 2，可与 US1 / US2 并行修改独立模块；`T014` 需与 `T008` 协调同一文件 `SessionController.cpp`
- **Polish (Phase 6)**: 依赖 Phase 3–5 全部完成

### Parallel Opportunities

- Phase 3 内部：`T004` 与 `T006`（测试文件独立）可在各自模块完成后并行；`T004` 与 Phase 4 的 `T007` 完全无文件冲突，可并行开发。
- Phase 4 内部：`T007` 与 Phase 5 的 `T012` / `T013` 无文件冲突，可并行。
- Phase 5 内部：`T012`（`ModelPaths`）与 `T013`（`ModelCatalog`）可并行；`T015` 各测试文件可并行更新。

---

## Implementation Strategy

### MVP First（先验证 US1）

1. 完成 Phase 1（T001）与 Phase 2（T002–T003）。
2. 完成 Phase 3（T004–T006）并验证紧凑歧义参考表构造与本地整句输入。
3. 随后增量交付 Phase 4（US2：OpenAI 兼容远端后端）与 Phase 5（US3：两档精简），最后执行 Phase 6 全量验证。
