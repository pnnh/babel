# Implementation Plan: 基于统计搭配与持久化个人记忆的上下文候选重排（选项 B）

**Branch**: `015-context-statistical-reranking` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/015-context-statistical-reranking/spec.md)

**Input**: Feature specification from `/specs/015-context-statistical-reranking/spec.md`

## Summary

在 `014` 基线之上建立面向 `fastpath` 与 `session` 层的统一上下文候选重排扩展点 `IContextReranker`（为后续 `016` 小模型神经重排器留出标准接口），并率先完成路线 1 统计重排闭环：新增本地持久化记忆存储 `UserLexiconStore`（独立 `user_lexicon.sqlite3` + 启动热加载内存哈希表 + 写穿落盘 + 静默异常降级 + 可选本地 `static-bigrams.tsv` 先验加载）；新增同步打分器 `StatisticalContextReranker`（30 天指数时间衰减、一元/二元/静态综合打分、冷启动零扰动早退以及选项 B 有门槛跨类浮升上限 3 条）；并在 `SessionController` 选词时即时学习有效词对、在每次 `submitKeystrokes()` 对齐 `manualOverride` 后同步重排锚定词元候选；最后在 `SettingsPanel.qml` 暴露记忆条数展示与一键清空操作，桌面工作台与 macOS IMKit 前端自动共享持久化记忆并保持策略 A/方案 B 全量兼容性。

## Technical Context

**Language/Version**: C++23（`babel_core` 快流重排与会话控制）、QML / Qt 6（`SettingsPanel.qml`）

**Primary Dependencies**: Qt6 (`Core`, `Qml`, `Quick`, `Gui`, `QuickControls2`, `Widgets`, `Network`)、`spdlog`、`unofficial-sqlite3`（复用既有依赖，零新增第三方库）

**Storage**: 独立 SQLite 数据库 `user_lexicon.sqlite3`（`user_unigram` + `user_bigram` WAL 模式，位于 `QStandardPaths::AppDataLocation`）+ 启动热加载内存 `unordered_map` + 可选纯文本 `static-bigrams.tsv`

**Testing**: GoogleTest + CTest（保持 `tests/CMakeLists.txt` `CONFIGURE_DEPENDS` 自动发现、macOS `PRE_TEST` 与 ad-hoc `codesign`）

**Target Platform**: macOS（同步保持纯标准 C++ / Qt / SQLite 可移植设计）

**Project Type**: 跨平台 C++/Qt6 桌面应用 + macOS IMKit 输入法守护进程（`macos/` 与 `ipc/` 协议零改动）

**Performance Goals**: 同步重排计算自身额外耗时 `<1ms`（纯内存 O(1) 哈希查询 90 个候选实测微秒级），端到端 `submitKeystrokes()` 与真实词库延迟严格维持 `<15ms` 目标，零异步候选跳变

**Constraints**: 冷启动零扰动（无学习历史且无静态表时 100% 等价于 `013` 方案 B）；不打破策略 A（不按 `1–9` 选词恒保留原始文本）；持久化目录只读或损坏时静默降级绝不崩溃；双端共用唯一实例实时共享记忆

**Scale/Scope**: 新增 5 个 C++ 核心文件（`ContextReranker.h`、`UserLexiconStore.{h,cpp}`、`StatisticalContextReranker.{h,cpp}`），修改 5 个既有文件（`DictionaryPaths.{h,cpp}`、`SessionController.{h,cpp}`、`SettingsPanel.qml`），新增 2 个单元测试文件与扩展 1 个集成测试文件

## Constitution Check

*GATE: Must pass before Phase 0 research. Re-check after Phase 1 design.*

*Language (宪章《语言与文档规范》)：本 plan 及同特性 research/data-model/quickstart/contracts 的说明性文字 MUST 使用简体中文；API/路径/库名等标识符可保留英文。*

对照 [.specify/memory/constitution.md](file:///Users/Larry/Projects/pnnh/babel/.specify/memory/constitution.md) 原则 I–VI 与《判定程序》(a)–(e) 逐项校验（Phase 0 与 Phase 1 设计后复核）：

1. **原则 I（显式需求是唯一授权范围）**：统一重排抽象、路线 1 持久化统计自学习与可选静态二元表加载、选项 B 跨类浮升以及设置界面清空入口均直接源于用户决策与 [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/015-context-statistical-reranking/spec.md) `FR-001`–`FR-010`；路线 2 小模型逻辑严格划归后续 `016` 特性，绝不提前夹带。✅
2. **原则 II（未决策不得默认）**：对工程设计与参数细化逐条执行《判定程序》(a)–(e)：
   - 外部可观察交互（选项 B 跨类浮升、两条路线拆分、持久化记忆、清空可控与冷启动保持 `013` 基线）均由用户直接决定 → **(a) 否**；
   - IPC 协议与工作台/IMKit 现有接口完全兼容，仅 `SessionController` 与 `SettingsPanel.qml` 增量新增只读计数与清空操作 → **(b) 否**；
   - 选词记忆严格存储于用户本地沙箱/应用数据目录且过滤数字/标点，支持一键彻底清空 → **(c) 否**；
   - 零新增第三方库与依赖（复用 `unofficial-sqlite3` 与标准 C++） → **(d) 否**；
   - 内存热点缓存查询使每词重排增量 `<0.1ms`，对延迟无负向影响 → **(e) 否**。
   - **内部默认细节单行记录**（依据原则 IV）：独立数据库命名 `user_lexicon.sqlite3`（WAL 模式）；可选静态 TSV 命名为 `dictionaries/static-bigrams.tsv`；30 天指数时间衰减半衰期；跨类浮升阈值 `b >= 0.8 || s >= 1.0 || u >= 1.8` 及首页最多浮升 3 项；在 `selectCandidate()` 时即时写入有效词元记忆；设置界面增设条目计数与“清空记忆”按钮。✅
3. **原则 III（推荐不是批准）**：所有关键路线决策均先征询并获得用户明确回复批准后才落地规划。✅
4. **原则 IV（内部细节低摩擦）**：上述阈值公式、文件命名与 SQLite WAL 设置均属常规内部工程实现，已在 [research.md](file:///Users/Larry/Projects/pnnh/babel/specs/015-context-statistical-reranking/research.md) 与 [data-model.md](file:///Users/Larry/Projects/pnnh/babel/specs/015-context-statistical-reranking/data-model.md) 清晰记录，无需反问打断。✅
5. **原则 V（最小必要修改）**：`FastCorrector`、`PinyinTrie`、`EnglishWordList`、`PinyinLattice`、`slowpath/`、`ipc/`、`macos/`、`Main.qml` 保持零改动；新能力以高内聚扩展模块外挂组装进 `SessionController`。✅
6. **原则 VI（预授权质量基线）**：计划纳入 `UserLexiconStoreTest.cpp`、`StatisticalContextRerankerTest.cpp` 与 `SessionControllerTest.cpp` 端到端集成测试，严格验证 `SC-001`–`SC-005` 及原有全量回归 100% 通过。✅

**门禁结论**：PASS（无违例，无 `[NEEDS CLARIFICATION]`）。

## Project Structure

### Documentation (this feature)

```text
specs/015-context-statistical-reranking/
├── spec.md                                              # 需求规格（已完成）
├── checklists/
│   └── requirements.md                                  # 规格质量检查单（已完成）
├── plan.md                                              # 本文件（/speckit-plan 产出）
├── research.md                                          # Phase 0 调研与算法/存储选型
├── data-model.md                                        # Phase 1 实体、DDL 与常量模型
├── quickstart.md                                        # Phase 1 构建与端到端验收指南
└── contracts/
    └── context-reranker-and-lexicon-contract.md         # Phase 1 重排接口、存储及 QML 契约
```

### Source Code (repository root)

```text
babel/
├── content/
│   ├── Main.qml                                         # [不变]
│   └── SettingsPanel.qml                                # [修改] 在学习提示开关下方增加个人选词记忆计数展示与“清空记忆”按钮
└── src/
    ├── fastpath/
    │   ├── ContextReranker.h                            # [新增] ContextWindow 与 IContextReranker 纯虚接口（015/016 共用）
    │   ├── UserLexiconStore.h                           # [新增] 本地持久化选词记忆库（SQLite WAL + 内存表 + 可选 TSV 静态先验）
    │   ├── UserLexiconStore.cpp                         # [新增]
    │   ├── StatisticalContextReranker.h                 # [新增] 时间衰减 + 综合打分 + 选项 B 跨类浮升同步重排器
    │   ├── StatisticalContextReranker.cpp               # [新增]
    │   ├── DictionaryPaths.h                            # [修改] 新增 conventionalUserLexiconDbPath() 与 conventionalStaticBigramsFilePath()
    │   ├── DictionaryPaths.cpp                          # [修改] 实现上述两约定路径
    │   ├── FastCorrector.{h,cpp}                        # [不变]
    │   ├── PinyinTrie.{h,cpp}                           # [不变]
    │   ├── EnglishWordList.{h,cpp}                      # [不变]
    │   └── PinyinLattice.{h,cpp}                        # [不变]
    ├── session/
    │   ├── SessionController.h                          # [修改] 持有 m_userLexiconStore / m_contextReranker，新增 userLexiconEntryCount、clearUserLexiconMemory()、userLexiconChanged() 与测试注入接口
    │   └── SessionController.cpp                        # [修改] bootstrap 装配持久化库、submitKeystrokes 提取上下文并调用 rerank()、selectCandidate 即时学词、clearUserLexiconMemory 实现
    ├── slowpath/                                        # [不变]
    ├── ipc/                                             # [不变]
    └── inject/                                          # [不变]

macos/                                                   # [不变] 守护进程侧直接由 SessionController 托管共享记忆与重排

tests/
├── fastpath/
│   ├── UserLexiconStoreTest.cpp                         # [新增] 覆盖持久化跨实例、30天时间衰减、TSV 加载/畸形忽略、只读/损坏降级、清空记忆与标点过滤
│   └── StatisticalContextRerankerTest.cpp               # [新增] 覆盖冷启动零扰动、选项 B 跨类浮升（中文前驱后拼音反超英文）、最多3项置顶、同层重排及 <1ms 性能基线
└── session/
    └── SessionControllerTest.cpp                        # [修改] 新增工作台与 IMKit 共享选词学习、跨重启验证、清空恢复冷启动及策略 A 不变验证
```

**Structure Decision**: 在 `babel/src/fastpath/` 扩展重排接口与持久化记忆组件（利用 `babel/src/CMakeLists.txt` 的 `GLOB_RECURSE CONFIGURE_DEPENDS` 自动纳入新 `.cpp` 编译），通过 `SessionController` 零侵入装配给双端使用，保持模块解耦且易于下一特性 `016` 叠加。

## Complexity Tracking

> 无宪法门禁违例，无需额外复杂度豁免论证。
