# Implementation Plan: 基于轻量本地小模型的语义上下文候选重排（路线 2）

**Branch**: `016-neural-context-reranker` | **Date**: `2026-12-04` | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/016-neural-context-reranker/spec.md)

**Input**: Feature specification from `/specs/016-neural-context-reranker/spec.md`

## Summary

在已提交的 `015-context-statistical-reranking`（提交 `b6ea20b`）统一 `IContextReranker` 抽象与持久化统计记忆基线之上，实施上下文重排的路线 2（轻量本地小模型语义重排）：在 [ModelPaths](file:///Users/Larry/Projects/pnnh/babel/babel/src/slowpath/ModelPaths.h) 镜像约定路径协议增加完全独立于慢流整句模型的轻量重排模型定位（`qwen2.5-0.5b-instruct-q4_k_m.gguf` / `BABEL_RERANKER_MODEL_PATH`）；新增 `INeuralContextPredictor` 与 `LlamaNeuralContextPredictor` 在独立 `llama_model` / `llama_context`（`n_ctx = 512`）上于单工作线程执行单次 prefill `next_token_logits` Top-`1024` 词片概率提取；新增 `NeuralContextCache`（LRU 容量 `32` + 最新槽位合并 + 单调 `generation` 丢弃过期任务），在词边界或前词选定后异步预热，实际击键渲染仅做严格同步 O(1) 查表，彻底杜绝异步候选跳变；新增 `HybridContextReranker` 实现 `IContextReranker`，将神经语义信号与 `015` 个人记忆得分按优先级层级（用户二元习惯 > 静态/强神经 > 强一元）融合，执行首页上限 `3` 项的选项 B 跨类浮升；最后在 [SessionController](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.h) 与 [SettingsPanel.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/SettingsPanel.qml) 接入后台预热触发、开关与模型可用性展示，确保缺失/损坏/关闭开关时零崩溃无缝回归 `015`/`013` 基线并由桌面工作台与 macOS IMKit 双向实时共享。

## Technical Context

**Language/Version**: C++23（`babel_core` 快流重排器、轻量预测器与会话控制）、QML / Qt 6（`SettingsPanel.qml`）

**Primary Dependencies**: Qt6 (`Core`, `Qml`, `Quick`, `Gui`, `QuickControls2`, `Widgets`, `Network`)、`llama.cpp`（复用已有可选链接与 `BABEL_HAVE_LLAMA_CPP` 条件宏，零新增外部依赖）、`spdlog`、`unofficial-sqlite3`

**Storage**: 纯内存线程安全 LRU 缓存（`NeuralContextCache`，容量 `32`，复用 `015` `UserLexiconStore` 的 SQLite 个人记忆库不新增磁盘库表）；轻量语义重排开关以会话运行态默认开启（可用且开启时生效）

**Testing**: GoogleTest + CTest（沿用 `tests/CMakeLists.txt` `CONFIGURE_DEPENDS` 自动发现、macOS `PRE_TEST` 与 ad-hoc `codesign`，结合纯 C++ Mock `INeuralContextPredictor` 验证决定性行为与时序边界）

**Target Platform**: macOS（同步保持纯标准 C++ / Qt / `llama.cpp` 可移植设计）

**Project Type**: 跨平台 C++/Qt6 桌面应用 + macOS IMKit 输入法守护进程（`macos/`、`ipc/`、`slowpath/LlmEngine` 均零改动）

**Performance Goals**: 击键候选生成与融合重排保持严格同步，缓存查找与 `HybridContextReranker` 计算总增量 `<1ms`（真实词库端到端保持 `<15ms`），后台完成写入缓存引发的界面候选跳变次数严格为 `0`

**Constraints**: 个人学习搭配（单次点击 `statScore ≈ 9.01 > kMaxNeuralScore = 7.5`）恒优先于通用神经先验；轻量模型独立于慢流整句模型加载与降解，文件缺失/损坏/未链接 `llama.cpp` 或开关关闭时静默退回 `015` 统计重排；严禁注入词表外幻觉候选、严禁修改策略 A 与方案 B 展示格式

**Scale/Scope**: 新增 6 个核心源码文件（`NeuralContextPredictor.{h,cpp}`、`NeuralContextCache.{h,cpp}`、`HybridContextReranker.{h,cpp}`），修改 5 个既有文件（`ModelPaths.{h,cpp}`、`SessionController.{h,cpp}`、`SettingsPanel.qml`），新增 2 个单元测试文件（`NeuralContextCacheTest.cpp`、`HybridContextRerankerTest.cpp`）并扩展 1 个集成测试文件（`SessionControllerTest.cpp`）

## Constitution Check

*GATE: Must pass before Phase 0 research. Re-check after Phase 1 design.*

*Language (宪章《语言与文档规范》)：本 plan 及同特性 research/data-model/quickstart/contracts 的说明性文字 MUST 使用简体中文；API/路径/库名等标识符可保留英文。*

对照 [.specify/memory/constitution.md](file:///Users/Larry/Projects/pnnh/babel/.specify/memory/constitution.md) 原则 I–VI 与《判定程序》(a)–(e) 逐项校验（Phase 0 与 Phase 1 设计后复核）：

1. **原则 I（显式需求是唯一授权范围）**：独立轻量本地小模型语义预测、词边界异步预计算与零跳变缓存、路线 1+2 融合选项 B 跨类浮升（上限 3 项，个人习惯优先）、独立模型静默降级、设置页开关/状态展示及双端实时共享均直接源于 [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/016-neural-context-reranker/spec.md) `FR-001`–`FR-010` 与用户在第 8 轮提出的双路线演进决策；不顺带修改慢流 `LlmEngine` prompt 或做云端请求。✅
2. **原则 II（未决策不得默认）**：对工程细化逐条执行《判定程序》(a)–(e)：
   - 外部交互行为（冷启动选项 B 浮升、零跳变缓存、个人习惯优先、设置开关可见与静默回退）均已由用户审批与 `spec.md` 确定 → **(a) 否**；
   - IPC JSON 协议、词库模式与 `UserLexiconStore` 数据表结构完全兼容不变，仅 `SessionController` 增量提供 QML 开关与状态属性 → **(b) 否**；
   - 全流程本地离线执行，缓存仅驻留进程内存且设置可控，不新增磁盘隐私留存，不产生幻觉新词 → **(c) 否**；
   - 复用仓库已链接的 `llama.cpp`（已有条件编译宏 `BABEL_HAVE_LLAMA_CPP`）与标准库 `<thread>` / `<mutex>`，零新增依赖 → **(d) 否**；
   - 后台单线程异步执行 prefill + 最新槽位合并，UI 主线程 O(1) 内存查找 `<0.05ms`，绝无阻塞或队列积压 → **(e) 否**。
   - **既有模式沿用说明**：轻量重排模型路径发现严格沿用 `babel/src/slowpath/ModelPaths.cpp`（第 33–85 行）既有 `conventionalModelDirectory()`（含 `ApplicationName` 包含 `"Test"` 时的隔离保护）及环境变量覆盖模式（`BABEL_RERANKER_MODEL_PATH` 镜像 `BABEL_MODEL_PATH`）。
   - **内部默认细节单行记录**（依据原则 IV）：轻量默认文件名 `qwen2.5-0.5b-instruct-q4_k_m.gguf`（`n_ctx = 512`、单次 prefill Top-`1024` 词片提取、多字中文首字 `0.5x` 回退）；LRU 容量 `32`；上下文截取最近 `16` 个词元并用 `'\x1F'` 分隔成键；融合参数 `kNeuralMinSignalProb = 0.005`、`kNeuralPromoteProbThreshold = 0.03`、`kMaxNeuralScore = 7.5`、总浮升上限 `3`；`neuralRerankerEnabled` 会话态默认 `true`。✅
3. **原则 III（推荐不是批准）**：所有关键路线与交互约束均在规格定稿与用户批准“两条路线都做，先路线 1 后路线 2 + 选项 B”基础上落地，无擅自扩张。✅
4. **原则 IV（内部细节低摩擦）**：上述 logits Top-K 规模、LRU 容量、打分映射函数与线程池合并细节均已在 [research.md](file:///Users/Larry/Projects/pnnh/babel/specs/016-neural-context-reranker/research.md) 与 [data-model.md](file:///Users/Larry/Projects/pnnh/babel/specs/016-neural-context-reranker/data-model.md) 单行清晰记录。✅
5. **原则 V（最小必要修改）**：`FastCorrector`、`UserLexiconStore`、`StatisticalContextReranker`、`LlmEngine`、`ModelCatalog`、`ipc/`、`macos/`、`Main.qml` 均保持零改动；新组件高内聚挂载进 `SessionController`。✅
6. **原则 VI（预授权质量基线）**：规划纳入 `NeuralContextCacheTest.cpp`、`HybridContextRerankerTest.cpp` 与 `SessionControllerTest.cpp` 集成回归测试，完整覆盖 `SC-001`–`SC-005` 及全量既有 CTest 零退化。✅

**门禁结论**：PASS（无违例，无 `[NEEDS CLARIFICATION]`）。

## Project Structure

### Documentation (this feature)

```text
specs/016-neural-context-reranker/
├── spec.md                                      # 需求规格（已完成）
├── checklists/
│   └── requirements.md                          # 规格质量检查单（16/16 PASS）
├── plan.md                                      # 本文件（/speckit-plan 产出）
├── research.md                                  # Phase 0 调研、llama.cpp 接口核实与并发/打分选型
├── data-model.md                                # Phase 1 实体、常数、缓存结构与接口定义
├── quickstart.md                                # Phase 1 构建与端到端验收指南（SC-001–SC-005）
└── contracts/
    └── neural-reranker-contract.md              # Phase 1 异步缓存、融合重排及 QML 状态契约
```

### Source Code (repository root)

```text
babel/
├── content/
│   ├── Main.qml                                 # [不变]
│   └── SettingsPanel.qml                        # [修改] 在个人选词记忆下方增加轻量语义重排开关与模型可用性状态展示
└── src/
    ├── fastpath/
    │   ├── ContextReranker.h                    # [不变] 复用 015 统一 IContextReranker / ContextWindow
    │   ├── UserLexiconStore.{h,cpp}             # [不变]
    │   ├── StatisticalContextReranker.{h,cpp}   # [不变]
    │   ├── NeuralContextPredictor.h             # [新增] NeuralPredictionSnapshot、INeuralContextPredictor 与 LlamaNeuralContextPredictor
    │   ├── NeuralContextPredictor.cpp           # [新增] 独立 llama.cpp 单次 prefill next_token_logits Top-K 词片概率提取
    │   ├── NeuralContextCache.h                 # [新增] 单工作线程异步预热、最新槽位合并与 LRU(32) 零跳变查询缓存
    │   ├── NeuralContextCache.cpp               # [新增]
    │   ├── HybridContextReranker.h              # [新增] 路线 1 统计 + 路线 2 语义融合重排器（实现 IContextReranker）
    │   ├── HybridContextReranker.cpp            # [新增]
    │   └── FastCorrector.{h,cpp}                # [不变]
    ├── slowpath/
    │   ├── ModelPaths.h                         # [修改] 新增 conventionalRerankerModelFilePath() 与 resolveRerankerModelFilePath()
    │   ├── ModelPaths.cpp                       # [修改] 实现轻量重排模型约定路径与 BABEL_RERANKER_MODEL_PATH 解析
    │   ├── LlmEngine.{h,cpp}                    # [不变]
    │   └── ModelCatalog.{h,cpp}                 # [不变]
    ├── session/
    │   ├── SessionController.h                  # [修改] 持有 m_neuralContextCache，新增开关/可用性/模型名属性与测试注入接口
    │   └── SessionController.cpp                # [修改] bootstrap 装配、词边界/选词后异步预热、开关切换即时重算
    └── ipc/                                     # [不变]

macos/                                           # [不变] 守护进程通过共享 SessionController 自动获益

tests/
├── fastpath/
│   ├── NeuralContextCacheTest.cpp               # [新增] 验证 LRU 淘汰、最新槽位合并、过期 generation 丢弃、析构安全性与 Prompt 拼接
│   └── HybridContextRerankerTest.cpp            # [新增] 验证冷启动语义跨类浮升、个人记忆优先于通用先验、开关/缓存缺失降级与 <1ms 延迟
└── session/
    └── SessionControllerTest.cpp                # [修改] 新增零跳变异步预热/命中/未命中、开关控制、缺失静默降级及工作台 ↔ IMKit 共享回归
```

**Structure Decision**: 将轻量模型封装、异步缓存与融合重排置于 `babel/src/fastpath/`（利用 `babel/src/CMakeLists.txt` `GLOB_RECURSE CONFIGURE_DEPENDS` 自动编译及链接既有 `llama` 目标），路径约定并入 `slowpath/ModelPaths` 与慢流主模型保持规范一致但运行时完全独立，经 `SessionController` 零侵入替换注入给工作台与 IMKit 双前端使用。

## Complexity Tracking

> 无宪法门禁违例，无需额外复杂度豁免论证。
