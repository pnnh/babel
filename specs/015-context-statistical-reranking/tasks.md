# 任务清单：基于统计搭配与持久化个人记忆的上下文候选重排（选项 B）

**输入**：来自 `/specs/015-context-statistical-reranking/` 的设计文档
**前置条件**：[plan.md](file:///Users/Larry/Projects/pnnh/babel/specs/015-context-statistical-reranking/plan.md)（必需）、[spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/015-context-statistical-reranking/spec.md)（必需）、[research.md](file:///Users/Larry/Projects/pnnh/babel/specs/015-context-statistical-reranking/research.md)、[data-model.md](file:///Users/Larry/Projects/pnnh/babel/specs/015-context-statistical-reranking/data-model.md)、[context-reranker-and-lexicon-contract.md](file:///Users/Larry/Projects/pnnh/babel/specs/015-context-statistical-reranking/contracts/context-reranker-and-lexicon-contract.md)、[quickstart.md](file:///Users/Larry/Projects/pnnh/babel/specs/015-context-statistical-reranking/quickstart.md)

**测试说明**：本清单包含与各用户故事严格对齐的单元测试与集成回归测试，用于在实现阶段验证冷启动零扰动、跨类浮升、跨重启持久化、可选静态先验、一键清空与双前端共享。

**语言约束**：除文件相对路径、技术标识符与命令外，任务描述均使用简体中文。

**格式说明**：`[P]` 表示可与同阶段无依赖任务并行执行（涉及不同文件）；`[US#]` 表示任务所属的用户故事；每条任务均包含精确的文件路径。

## Phase 1: Setup（路径约定与统一抽象接口）

**目的**：新增个人记忆库/静态先验文件的标准路径约定，并建立路线 1 与后续 `016` 路线 2 共享的 `IContextReranker` 抽象接口。

- [X] T001 扩展 `babel/src/fastpath/DictionaryPaths.h` 与 `babel/src/fastpath/DictionaryPaths.cpp`：新增 `conventionalUserLexiconDbPath()`（`<AppData>/user_lexicon.sqlite3`）与 `conventionalStaticBigramsFilePath()`（`<AppData>/dictionaries/static-bigrams.tsv`）
- [X] T002 [P] 创建统一上下文重排抽象接口 `babel/src/fastpath/ContextReranker.h`：定义 `ContextWindow`（含 `precedingTokens` 与 `immediatePrevToken()`）及 `IContextReranker::rerank(const ContextWindow &, std::vector<CandidateEntry> &) const`（供路线 1 与后续 `016` 路线 2 共享）

---

## Phase 2: Foundational（持久化记忆库核心基础设施）

**目的**：构建个人选词记忆的 SQLite + 内存热缓存存储层，所有用户故事均依赖该存储层提供的读写、衰减、静态先验与清空能力。

**⚠️ 关键前置**：Phase 3–5 依赖本阶段完成。

- [X] T003 实现 `babel/src/fastpath/UserLexiconStore.h` 与 `babel/src/fastpath/UserLexiconStore.cpp`：建立 `user_unigram` 与 `user_bigram` SQLite 表（WAL 模式 + `synchronous=NORMAL`）、启动全量热加载至内存哈希表、ASCII 英文小写归一化与标点/数字过滤、支持自定义时钟的 30 天指数时间衰减写入与查询、可选 UTF-8 TSV `static-bigrams.tsv` 加载（缺失/畸形行静默忽略）、只读或损坏时静默降级为纯内存态、以及 `clearAll()` 与 `totalUserEntryCount()`

**检查点**：`UserLexiconStore` 编译就绪后，统计重排（US1）、Session 接入（US2）与设置管理（US3）可按顺序推进。

---

## Phase 3: User Story 1 - 上下文统计驱动候选重排与选项 B 跨类浮升 (Priority: P1) 🎯 MVP

**目标**：在不破坏 `013` 冷启动静态基线的前提下，依据前驱上下文与历史选词频率执行有门槛的选项 B 跨类浮升与同层微调。

**独立测试标准**：在给定 `ContextWindow` 与候选集合上单独测试 `StatisticalContextReranker::rerank()`，无需启动完整 UI 或 SQLite 文件持久化即可验证冷启动 100% 保留 `013` 方案 B、跨类浮升门槛、首页浮升上限 3 项及 `<1ms` 延迟。

- [X] T004 [US1] 实现 `babel/src/fastpath/StatisticalContextReranker.h` 与 `babel/src/fastpath/StatisticalContextReranker.cpp`：实现 `IContextReranker`，包含冷启动零扰动早退（全 0 统计信号直接返回保留 `013` 方案 B 基线）、综合打分（`10*log1p(b) + 4*log1p(s) + 3*log1p(u)`）、选项 B 有门槛跨类浮升（`b >= 0.8 || s >= 1.0 || u >= 1.8`，二元优先，最多浮升 3 项至列表前列）、未浮升项保持方案 B 分层并支持同层微调及重算 `normalizedWeight`
- [X] T005 [P] [US1] 新增单元测试 `tests/fastpath/StatisticalContextRerankerTest.cpp`：验证冷启动 100% 保持 `013` 方案 B 与首页配额、中文前驱后拼音反超英文的选项 B 跨类浮升、强一元 2 次选词浮升、首页浮升上限 3 项防洗版、同层排序微调以及 90 候选同步重排 `<1ms` 性能基准（`SC-001`、`SC-003`、`SC-004`）

**检查点**：MVP 统计重排引擎与 `StatisticalContextRerankerTest` 可独立通过。

---

## Phase 4: User Story 2 - 即时选词学习与持久化记忆（含时间衰减与可配置静态先验）(Priority: P1)

**目标**：将 `IContextReranker` 与 `UserLexiconStore` 接入 `SessionController`，实现输入阶段上下文重排、选词后即时学习落盘与跨重启 30 天半衰期时间衰减记忆。

**独立测试标准**：通过双 `SessionController` 实例（或双 `UserLexiconStore` 实例）模拟重启后，验证二元搭配与一元习惯延续生效、60 天模拟衰减反超逻辑，以及标点/数字过滤与异常路径降级语义。

- [X] T006 [US2] 在 `babel/src/session/SessionController.h` 与 `babel/src/session/SessionController.cpp` 接入重排与即时学习：持有 `m_userLexiconStore` 与 `m_contextReranker` 并暴露测试注入接口；在 `bootstrapPlatformDefaults()` 装配持久化库与统计重排器；在 `submitKeystrokes()` 调用 `alignAndApplyManualOverrides()` 后构建包含有效前驱（优先取 `manualOverride`，跳过标点/数字）的 `ContextWindow` 并同步执行 `rerank()`；在 `selectCandidate()` 成功写入 `manualOverride` 后即时调用 `recordSelection(prevToken, selectedSurface)` 并发射 `userLexiconChanged()`
- [X] T007 [P] [US2] 新增持久化单元测试 `tests/fastpath/UserLexiconStoreTest.cpp`：验证 SQLite 跨实例重启恢复、30 天半衰期指数时间衰减（模拟 60 天后旧记录衰减并被近期新选词反超）、标点/数字过滤不入库、ASCII 大小写归一、只读或损坏路径静默降级不崩溃以及 `clearAll()` 清空语义（`SC-002`、`FR-010`）

**检查点**：`SessionController` 已完成上下文重排与选词学习闭环，持久化与衰减行为可独立验证。

---

## Phase 5: User Story 3 - 个人选词记忆清理与可观测管理 (Priority: P2)

**目标**：向设置面板暴露已学习条目计数与一键清空记忆接口，完成可选静态二元先验校验，并在 `SessionController` 层打通工作台与 IMKit 双前端实时共享回归测试。

**独立测试标准**：在设置界面或控制器中读取 `userLexiconEntryCount` 并调用 `clearUserLexiconMemory()` 后，计数器立即归零、活跃词元候选即时恢复 `013` 静态排序，且 `handleImeKeyDown()` 与工作台实时共享最新记忆状态。

- [X] T008 [US3] 在 `babel/src/session/SessionController.h` 与 `babel/src/session/SessionController.cpp` 暴露管理接口：新增只读 `Q_PROPERTY(int userLexiconEntryCount READ userLexiconEntryCount NOTIFY userLexiconChanged)` 与 `Q_INVOKABLE void clearUserLexiconMemory()`（清空记忆、重算当前活跃词元候选并发出信号）
- [X] T009 [P] [US3] 更新 `babel/content/SettingsPanel.qml`：在学习提示气泡开关下方新增“个人选词记忆（已学习 N 条）”状态展示与“清空记忆”按钮，点击触发 `SessionController.clearUserLexiconMemory()`
- [X] T010 [P] [US3] 扩展 `tests/fastpath/UserLexiconStoreTest.cpp`：补充 `static-bigrams.tsv` 可选静态先验测试（合法 TSV 触发冷启动提权、注释/空行/畸形行/缺失文件静默忽略）
- [X] T011 [US3] 扩展 `tests/session/SessionControllerTest.cpp`：新增端到端选词即时学习触发选项 B 跨类浮升、跨控制器实例持久化延续、`clearUserLexiconMemory()` 立即恢复 `013` 静态排序、策略 A 原文保留及工作台 ↔ IMKit (`handleImeKeyDown`) 实时共享同一记忆库的回归测试（`SC-001`–`SC-005`）

**检查点**：全部 3 个用户故事的算法、持久化、UI 管理与端到端回归测试全部就绪。

---

## Phase 6: Polish & Cross-Cutting Concerns（构建校验与端到端复核）

**目的**：完成全量构建与 CTest 验证，并对照 `quickstart.md` 与 `spec.md` 成功标准逐项验收。

- [X] T012 执行 `cmake build/macos && cmake --build build/macos --parallel 8 && ctest --test-dir build/macos -C Debug --output-on-failure`，确认新增源文件与测试目标自动纳入构建、编译零错误且 100% CTest 通过
- [X] T013 对照 `specs/015-context-statistical-reranking/quickstart.md` 与 `spec.md` `SC-001`–`SC-005` 逐项复核冷启动零扰动、跨类浮升、跨重启持久化、可选静态先验、一键清空及真实词库 `<15ms` 延迟基线

---

## 依赖关系与执行顺序

### 阶段依赖

- **Phase 1 (Setup)**: 无前置依赖，立即开始；`T001` 与 `T002` 可并行。
- **Phase 2 (Foundational)**: 依赖 `T001` 提供的标准路径约定（`T003`）。
- **Phase 3 (US1 - P1 MVP)**: 依赖 `T002`（`ContextReranker.h`）与 `T003`（`UserLexiconStore`）；`T004` 完成后立即执行 `T005` 验证。
- **Phase 4 (US2 - P1)**: 依赖 `T001`、`T003`、`T004`；`T006` 与 `T007` 文件互不重叠，可并行执行。
- **Phase 5 (US3 - P2)**: `T008` 依赖 `T006` 对 `SessionController` 的修改；`T009`（QML）依赖 `T008` 接口设计约定（可与 `T008` 同期开发，联调时对齐属性/方法签名）；`T010` 须在 `T007` 完成后追加同一测试文件；`T011` 依赖 `T006`、`T008` 完成。
- **Phase 6 (Polish)**: 依赖所有开发与测试任务（`T001`–`T011`）完成。

### 同文件串行约束

- `babel/src/session/SessionController.{h,cpp}`：`T006` → `T008`（严格串行）
- `tests/fastpath/UserLexiconStoreTest.cpp`：`T007` → `T010`（严格串行）

### 并行机会举例

```text
# Phase 1 并行：
Task: T001 (DictionaryPaths.{h,cpp})
Task: T002 (ContextReranker.h)

# Phase 4 并行（T003/T004 就绪后）：
Task: T006 (SessionController 接入重排与学习)
Task: T007 (UserLexiconStoreTest 核心持久化和衰减测试)

# Phase 5 部分并行（T007/T008 就绪后）：
Task: T009 (SettingsPanel.qml UI 更新)
Task: T010 (UserLexiconStoreTest 补充 static-bigrams.tsv 用例)
```

---

## 实施策略

### MVP 优先（Phase 1 + Phase 2 + Phase 3）

1. 完成 **Phase 1 (`T001`–`T002`)** 与 **Phase 2 (`T003`)**，落地接口抽象与持久化记忆库；
2. 完成 **Phase 3 (`T004`–`T005`)**，形成可独立通过 `StatisticalContextRerankerTest` 的最小可用核心（MVP）；
3. 随后增量交付 **Phase 4 (`T006`–`T007`)** 打通 `SessionController` 选词闭环与持久化，再交付 **Phase 5 (`T008`–`T011`)** 设置清理能力与端到端回归，最后执行 **Phase 6 (`T012`–`T013`)** 全量构建验证。

### 说明

- `babel/src/CMakeLists.txt` 与 `tests/CMakeLists.txt` 采用 `GLOB` 自动扫描源码，但新增文件后必须在 `T012` 重新运行 `cmake build/macos` 刷新构建列表。
- 本文档仅规划开发与验证任务，不含源码修改；执行阶段请通过 `/speckit-implement` 逐步推进并勾选 `[x]`。
