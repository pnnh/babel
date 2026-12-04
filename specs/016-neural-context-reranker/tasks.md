# 任务清单：基于轻量本地小模型的语义上下文候选重排（路线 2）

**输入**：来自 `/specs/016-neural-context-reranker/` 的设计文档
**前置条件**：[plan.md](file:///Users/Larry/Projects/pnnh/babel/specs/016-neural-context-reranker/plan.md)（必需）、[spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/016-neural-context-reranker/spec.md)（必需）、[research.md](file:///Users/Larry/Projects/pnnh/babel/specs/016-neural-context-reranker/research.md)、[data-model.md](file:///Users/Larry/Projects/pnnh/babel/specs/016-neural-context-reranker/data-model.md)、[neural-reranker-contract.md](file:///Users/Larry/Projects/pnnh/babel/specs/016-neural-context-reranker/contracts/neural-reranker-contract.md)、[quickstart.md](file:///Users/Larry/Projects/pnnh/babel/specs/016-neural-context-reranker/quickstart.md)

**测试说明**：本清单包含与各用户故事严格对齐的单元测试与端到端回归测试，借助确定性 Mock 预测器与慢预测时序替身在无真模型文件情况下即可完备验证冷启动语义浮升、零跳变缓存、个人习惯优先与降级等价性。

**语言约束**：除文件相对路径、技术标识符与命令外，任务描述均使用简体中文。

**格式说明**：`[P]` 表示可与同阶段无依赖任务并行执行（涉及不同文件）；`[US#]` 表示任务所属的用户故事；每条任务均包含精确的文件路径。

## Phase 1: Setup（轻量模型路径约定）

**目的**：新增独立于慢流整句模型的轻量上下文重排模型约定路径及环境变量覆盖测试。

- [X] T001 扩展 `babel/src/slowpath/ModelPaths.h` 与 `babel/src/slowpath/ModelPaths.cpp`：新增 `conventionalRerankerModelFilePath()`（`<models>/qwen2.5-0.5b-instruct-q4_k_m.gguf`）与 `resolveRerankerModelFilePath()`（优先 `BABEL_RERANKER_MODEL_PATH`，沿用测试目录隔离与 `~` 展开）
- [X] T002 [P] 扩展 `tests/slowpath/ModelPathsTest.cpp`：验证 `conventionalRerankerModelFilePath()` 默认文件名以及 `BABEL_RERANKER_MODEL_PATH` 环境变量覆盖与 `~` 展开行为

---

## Phase 2: Foundational（轻量预测抽象、Llama Prefill 与零跳变缓存）

**目的**：构建独立 `llama.cpp` 单次 prefill 语义预测器与单工作线程异步预计算 LRU 缓存，所有用户故事均依赖该基础设施。

**⚠️ 关键前置**：Phase 3–5 依赖本阶段完成。

- [X] T003 创建 `babel/src/fastpath/NeuralContextPredictor.h` 与 `babel/src/fastpath/NeuralContextPredictor.cpp`：定义 `NeuralPredictionSnapshot`（含 `scoreForSurface()` 精确匹配及多字中文首字 `0.5x` 回退）、`INeuralContextPredictor` 纯虚接口与 `LlamaNeuralContextPredictor`（独立 `llama_model`/`llama_context` `n_ctx=512`、单次 `llama_decode` 读取 `llama_get_logits_ith(-1)` Top-`1024` 词片归一化概率、文件缺失/损坏或 `BABEL_HAVE_LLAMA_CPP==0` 静默降级 `isAvailable()==false`）
- [X] T004 创建 `babel/src/fastpath/NeuralContextCache.h` 与 `babel/src/fastpath/NeuralContextCache.cpp`：实现单工作线程异步预热（析构安全 `join()`）、最新待办槽位合并与单调 `generation` 过期丢弃、`LRU(32)` 线程安全 O(1) 只读 `lookup()`、`formatPromptAndKey()`（最近 `16` 词元跨语种拼接与 `'\x1F'` 分隔键）、`setEnabled()`/`isEnabled()`/`isAvailable()`/`modelName()`/`clear()`，且后台写入缓存严禁触发 UI 回调

**检查点**：`NeuralContextPredictor` 与 `NeuralContextCache` 编译就绪后，融合重排（US1）、预计算接入（US2）与设置控制（US3）可按序推进。

---

## Phase 3: User Story 1 - 冷启动零历史下的语境语义预测与选项 B 跨类浮升 (Priority: P1 🎯 MVP)

**目标**：将路线 2 神经语义快照与路线 1 持久化统计融合实现 `IContextReranker`，在冷启动下支持语义驱动选项 B 跨类浮升并确保个人二元习惯绝对优先。

**独立测试标准**：利用 `HybridContextRerankerTest` 结合确定性 Mock `INeuralContextPredictor` 与内存 `UserLexiconStore`，无需真模型或 UI 启动即可独立验证冷启动语义浮升、首字 `0.5x` 回退、个人二元优先于通用先验、首页上限 `3` 项及 `<1ms` 重排耗时。

- [X] T005 [US1] 创建 `babel/src/fastpath/HybridContextReranker.h` 与 `babel/src/fastpath/HybridContextReranker.cpp`：实现 `IContextReranker`，融合 `UserLexiconStore` 与 `NeuralContextCache` 只读快照（`neuralScore = min(7.5, 6.0 * log1p(p / 0.02))`、`kNeuralMinSignalProb = 0.005`、`kNeuralPromoteProbThreshold = 0.03`），实现冷启动零扰动早退、选项 B 分层跨类浮升（用户二元 `tier=2` > 静态/强神经 `tier=1` > 强一元 `tier=0`，首页总上限 `3` 项）、未浮升项保持连续同源区段稳定微调并重算 `normalizedWeight`
- [X] T006 [P] [US1] 新增单元测试 `tests/fastpath/HybridContextRerankerTest.cpp`：使用确定性 Mock 快照验证冷启动语义跨类浮升突破 `ExactEnglish`、多字中文首字 `0.5x` 回退、个人二元记忆（单次点击 `~9.01`）100% 优先于通用高概率神经先验（`<=7.5`）、首页浮升总上限 `3` 项、缓存未命中/开关关闭/模型不可用完全等价于 `015`/`013` 基线以及 90 候选同步重排 `<1ms`（`SC-001`、`SC-003`、`SC-004`）

**检查点**：MVP 融合重排内核与 `HybridContextRerankerTest` 可独立通过。

---

## Phase 4: User Story 2 - 词边界后台预计算与零跳变同步查表体验 (Priority: P1)

**目标**：验证缓存并发调度、过期上下文丢弃与生命周期安全，并将词边界/选词后异步预热和 `HybridContextReranker` 接入 `SessionController`，严格保障零异步候选跳变。

**独立测试标准**：通过 `NeuralContextCacheTest` 慢速 Mock 预测器与快速改写序列验证缓存淘汰、槽位合并、过期 `generation` 丢弃与析构安全性；并在 `SessionController` 验证后台预测完成期间 `currentCandidatesChanged` 零额外触发。

- [X] T007 [P] [US2] 新增单元测试 `tests/fastpath/NeuralContextCacheTest.cpp`：验证 `LRU(32)` 淘汰、跨语种 `formatPromptAndKey()` 拼接与 `16` 词截断、慢速 Mock 预测器下连续快打最新槽位合并与过期 `generation` 丢弃、析构安全回收无悬挂线程，以及缺失/损坏 GGUF 构造 `LlamaNeuralContextPredictor` 静默降级 `isAvailable()==false`（`SC-002`、`SC-004`）
- [X] T008 [US2] 在 `babel/src/session/SessionController.h` 与 `babel/src/session/SessionController.cpp` 接入异步预热与融合重排：持有 `m_neuralContextCache` 并暴露 `setNeuralContextPredictor()` 测试注入接口；在 `bootstrapPlatformDefaults()` 独立加载 `LlamaNeuralContextPredictor` 并装配 `HybridContextReranker`；在 `selectCandidate()` 选词后、尾随空格词边界与未命中前文时触发 `prefetchAsync()`；确保后台预测完成绝不发射 `currentCandidatesChanged()` 或 `imeCompositionChanged()`

**检查点**：后台异步预热与 `SessionController` 零跳变同步查表闭环已打通。

---

## Phase 5: User Story 3 - 开关控制、可用性展示、静默降级与双端共享 (Priority: P2)

**目标**：向设置面板暴露轻量语义重排开关与模型可用性状态，并在 `SessionController` 层打通全部降级、开关切换及工作台 ↔ IMKit 双前端实时共享端到端回归测试。

**独立测试标准**：切换 `SessionController.neuralRerankerEnabled` 即刻同步重算活跃候选与可用性信号，工作台与 `handleImeKeyDown()` IMKit 端立刻观测到一致的语义排序或降级基线。

- [X] T009 [US3] 在 `babel/src/session/SessionController.h` 与 `babel/src/session/SessionController.cpp` 暴露开关与状态属性：新增 `neuralRerankerEnabled`（读写，默认 `true`，切换即时重算活跃候选并通知双端）、`neuralRerankerAvailable`（只读）、`neuralRerankerModelName`（只读）与 `neuralRerankerStateChanged()` 信号
- [X] T010 [P] [US3] 更新 `babel/content/SettingsPanel.qml`：在“个人选词记忆”控制行下方新增纯 `Rectangle` 滑轨开关“轻量语义重排”与模型可用性状态展示文案，绑定 `SessionController.neuralRerankerEnabled`、`neuralRerankerAvailable` 与 `neuralRerankerModelName`
- [X] T011 [US3] 扩展 `tests/session/SessionControllerTest.cpp`：新增冷启动语义跨类浮升、慢预测器未命中即时兜底且后台完成后零异步跳变（`currentCandidatesChanged` 计数不变）、个人选词反超通用神经先验、缺失模型静默降级、开关关闭即刻退回 `015`/`013` 以及工作台 ↔ IMKit (`handleImeKeyDown`) 实时共享预热缓存与开关状态的端到端回归测试（`SC-001`–`SC-005`）

**检查点**：全部 3 个用户故事的预测、缓存、融合打分、UI 开关与端到端回归测试全部就绪。

---

## Phase 6: Polish & Cross-Cutting Concerns（构建校验与端到端复核）

**目的**：完成全量构建与 CTest 验证，并对照 `quickstart.md` 与 `spec.md` 成功标准逐项验收。

- [X] T012 执行 `cmake build/macos && cmake --build build/macos --parallel 8 && ctest --test-dir build/macos -C Debug --output-on-failure`，确认新增源文件与测试目标自动纳入编译链接、零编译错误且 100% CTest 通过
- [X] T013 对照 `specs/016-neural-context-reranker/quickstart.md` 与 `spec.md` `SC-001`–`SC-005` 逐项复核冷启动语义浮升、零跳变缓存、个人优先、降级安全、双端共享及真实词库 `<15ms` 延迟基线

---

## 依赖关系与执行顺序

### 阶段依赖

- **Phase 1 (Setup)**: 无前置依赖，立即开始；`T001` 完成后可对齐验证 `T002`。
- **Phase 2 (Foundational)**: 依赖 Phase 1（`ModelPaths`）；`T003` 提供 `NeuralPredictionSnapshot`/`INeuralContextPredictor` 供 `T004`（`NeuralContextCache`）使用。
- **Phase 3 (US1 - P1 🎯 MVP)**: 依赖 `T003`、`T004`；`T005`（`HybridContextReranker`）完成后执行 `T006` 单元测试。
- **Phase 4 (US2 - P1)**: `T007`（`NeuralContextCacheTest`）仅依赖 `T003`/`T004`，可与 `T006` 并行；`T008` 依赖 `T001`、`T003`、`T004`、`T005`。
- **Phase 5 (US3 - P2)**: `T009` 须在 `T008` 对 `SessionController` 修改之后串行执行；`T010`（QML）可与 `T009` 并行对齐属性契约；`T011` 依赖 `T008`、`T009`。
- **Phase 6 (Polish)**: 依赖所有开发与测试任务（`T001`–`T011`）完成。

### 同文件串行约束

- `babel/src/session/SessionController.{h,cpp}`：`T008` → `T009`（严格串行）

### 并行机会举例

```text
# Phase 1 并行：
Task: T001 (ModelPaths.{h,cpp} 接口与实现)
Task: T002 (ModelPathsTest.cpp 用例扩展，对齐 T001 函数名后并行)

# Phase 3 / Phase 4 测试并行（T004、T005 就绪后）：
Task: T006 (HybridContextRerankerTest.cpp 融合打分与优先级测试)
Task: T007 (NeuralContextCacheTest.cpp 缓存调度与过期丢弃测试)

# Phase 5 并行（T008 就绪后）：
Task: T009 (SessionController 开关与状态属性)
Task: T010 (SettingsPanel.qml 开关与状态展示)
```

---

## 实施策略

### MVP 优先（Phase 1 + Phase 2 + Phase 3）

1. 完成 **Phase 1 (`T001`–`T002`)** 与 **Phase 2 (`T003`–`T004`)**，落地独立模型路径、单次 prefill logits 抽取与异步零跳变 LRU 缓存；
2. 完成 **Phase 3 (`T005`–`T006`)**，落地 `HybridContextReranker` 并以 `HybridContextRerankerTest` 独立验证路线 1+2 融合、冷启动浮升与个人习惯优先；
3. 随后增量交付 **Phase 4 (`T007`–`T008`)** 接入 `SessionController` 预热闭环，**Phase 5 (`T009`–`T011`)** 暴露设置开关与双端共享回归，最后执行 **Phase 6 (`T012`–`T013`)** 全量构建验证。

### 说明

- `babel/src/CMakeLists.txt` 与 `tests/CMakeLists.txt` 采用 `GLOB` 自动扫描源码并由 `babel_core` 自动传播 `BABEL_HAVE_LLAMA_CPP` 与 `llama` 链接目标，新增文件后必须在 `T012` 重新运行 `cmake build/macos` 刷新构建工程。
- 本文档仅规划开发与验证任务，不含源码修改；执行阶段请通过 `/speckit-implement` 逐步推进并勾选 `[x]`。
