# 技术调研与架构决策：`015-context-statistical-reranking`

**Branch**: `015-context-statistical-reranking` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/015-context-statistical-reranking/spec.md)

本文件记录 `/speckit-plan` Phase 0 对架构注入点、持久化存储、可选静态先验、时间衰减打分、选项 B 跨类浮升以及设置面板管控的调研结论与决策依据。

---

## 1. 统一重排抽象接口与执行时机

- **Decision**:
  - 新增纯虚接口头文件 `babel/src/fastpath/ContextReranker.h`，定义上下文快照结构 `ContextWindow`（携带紧邻有效前驱词元与有序前序词元序列）与 `IContextReranker::rerank(const ContextWindow &context, std::vector<CandidateEntry> &candidates) const`。
  - 在 `SessionController::submitKeystrokes()` 调用 `alignAndApplyManualOverrides(lattice)` 之后、触发 `refreshNormalizedAndSlowPath()` 之前，对当前光标锚定格位（`lattice.currentTokenIndex`）的 `candidates` 同步执行 `m_contextReranker->rerank(...)`。
- **Rationale**:
  - 在策略 A 非破坏性架构下，原始输入串仍保留为字母拼写（如 `"wo he"`），唯有经过 `alignAndApplyManualOverrides(lattice)` 叠加上前序词位已选中的 `manualOverride`（如 `"我"`）后，才能抽取到准确的已定前文（`["我"]`）。
  - 将重排置于此位置既能保持 `FastCorrector::buildLattice()` 纯净只读、不破坏既有快流单元测试契约，又能确保每次击键 100% 同步无跳变完成；同时为后续 `016-neural-context-reranker`（复用同一 `IContextReranker` 接口或组合包装器在词边界增量预计算 logits）留下极干净的扩展锚点。
- **Alternatives considered**:
  - 在 `FastCorrector::buildLattice()` 内部执行重排：无法获知用户在会话中已手动选择的 `manualOverride` 前驱词，难以捕捉中文上下文共现，已否决。

---

## 2. 持久化存储架构（`user_lexicon.sqlite3` + 启动热加载内存 + 写穿落盘）

- **Decision**:
  - 新增 `babel/src/fastpath/UserLexiconStore.{h,cpp}`，持久化库路径由 `DictionaryPaths::conventionalUserLexiconDbPath()` 提供（位于 `QStandardPaths::AppDataLocation / "user_lexicon.sqlite3"`，与只读词库 `dictionary.sqlite3` 同级）。
  - SQLite 表结构包含 `user_unigram(token TEXT PRIMARY KEY, count REAL NOT NULL, last_used_sec INTEGER NOT NULL)` 与 `user_bigram(prev_token TEXT NOT NULL, token TEXT NOT NULL, count REAL NOT NULL, last_used_sec INTEGER NOT NULL, PRIMARY KEY(prev_token, token))`，启用 `PRAGMA journal_mode=WAL;` 与 `PRAGMA synchronous=NORMAL;`。
  - 初始化阶段将两张表一次性热加载进内存 `unordered_map`；候选重排期全程纯内存 `O(1)` 哈希查询（耗时 `<0.05ms`）；用户每次选词触发写穿式更新（同时更新内存映射与 SQLite UPSERT）；若目录只读、文件损坏或数据库打开失败，静默记录 warn 日志并自动退化为纯内存记录或零影响降级，不抛出异常、不阻塞用户输入。
- **Rationale**:
  - 直接复用项目既有依赖 `unofficial-sqlite3`，零新增第三方包；拆分为独立库文件可避免与 `dictionary.sqlite3` 重建产生并发锁冲突或误删用户选词记忆；内存读 + 写穿 SQLite 同时满足亚毫秒级重排实时性与跨重启持久化。
- **Alternatives considered**:
  - 每次击键实时打开/查询 SQLite 磁盘表：存在磁盘 I/O 抖动导致突破 15ms 预算的风险，已否决；
  - 纯文本 JSON 整文件写盘：伴随记忆条目增多写放大严重且断电易写半截，已否决。

---

## 3. 可选静态二元统计先验加载策略

- **Decision**:
  - `DictionaryPaths` 新增 `conventionalStaticBigramsFilePath()`（`conventionalDictionaryDirectory() / "static-bigrams.tsv"`）。
  - `UserLexiconStore` 支持附带加载可读的 UTF-8 TSV 静态二元表（格式：`prev_token\ttarget_token\tweight`，忽略空行、`#` 注释行、非法字段数与非正浮点数行），在内存形成双层哈希索引 `StaticBigramTable`。
  - 文件不存在、为空或格式受损时静默忽略（返回空静态表，不报用户错误，不触发任何网络请求）。
- **Rationale**:
  - 与既有 `common-english-words.txt` 随包约定目录机制完全一致；支持按需投放领域/通用二元先验提升冷启动体验，同时确保核心仓零体积膨胀与纯离线能力。
- **Alternatives considered**:
  - 集成 KenLM 等 C++ 语言模型三方库及内置大模型文件：引入额外编译维护及包体积开销，违背轻量演进思路，已否决。

---

## 4. 时间衰减模型、打分公式与选项 B 有门槛跨类浮升

- **Decision**:
  - 新增 `babel/src/fastpath/StatisticalContextReranker.{h,cpp}` 实现 `IContextReranker`，并支持注入可选自定义时钟 `ClockFn`（用于无等待单元测试）：
    - **指数时间衰减**：半衰期 `kHalfLifeDays = 30.0` 天，`effectiveWeight(count, dtSec) = count * exp(-ln(2) * max(0.0, dtSec) / (30.0 * 86400.0))`；重复记录时按时间衰减旧累计值后再加 `1.0`，并更新 `last_used_sec` 为当前时刻。
    - **键名规范化**：ASCII 纯字母词统一转小写存储与查询，使 `"Today"` / `"today"` 共享搭配记忆；中文按原 UTF-8 词形精确存储与查询。
    - **冷启动零扰动早退**：遍历所有候选，若对任意候选均满足 `bigramEff == 0 && staticPrior == 0 && unigramEff == 0`，函数立刻 `return`，100% 原封不动维持 `013` 方案 B 顺序与首页 3:3:3 跨类配额。
    - **综合上下文打分**：`contextScore = 10.0 * std::log1p(b) + 4.0 * std::log1p(s) + 3.0 * std::log1p(u)`。
    - **选项 B 跨类浮升与层内微调**：
      - 凡满足 `b >= 0.8 || s >= 1.0 || u >= 1.8` 的候选归为“高置信浮升候选”（即至少有 1 次近期二元搭配记录 `b >= 0.8`，或静先验强命中 `s >= 1.0`，或至少 2 次近期一元偏好 `u >= 1.8`）；
      - 高置信浮升组内按“存在二元证据（`b > 0 || s > 0`）优先 → `contextScore` 降序 → 原方案 B 索引升序”排列，最多取前 `kMaxPromotedCandidates = 3` 条置顶至列表最前面（突破原跨类边界，如中文前文后的拼音汉字可直达第 1 位）；
      - 其余未置顶候选保留在各自原始 `CandidateEntry::Source` 层内，组内仅在存在非零 `contextScore` 时按 `contextScore` 降序（同分保持原词频索引顺）调整，且保留“未选词策略 A 原样输出”。
- **Rationale**:
  - 满足 `SC-001`：用户仅需选 1 次上下文词对（如选过 `"我"` 后再选 `"he 和"`，`b = 1.0 >= 0.8`），下次同一语境下 `"he 和"` 立即跃升至第 1 项；
  - 满足 `SC-003`：冷启动零扰动早退及高置信门槛确保未经学习的词不会莫名打乱首页 3:3:3 跨类可见性；
  - `30` 天半衰期配合每次叠加先衰减旧值，可保证连续选用新词汇自然淘汰过时旧词。
- **Alternatives considered**:
  - 直接将所有候选按合并分数全表扁平重排：在局部有一点一元记忆时容易把大量同源前缀全部挤到首页第 1 页、破坏多类并存可见性，已否决。

---

## 5. 选词学习时机与防噪声规则

- **Decision**:
  - 在 `SessionController::selectCandidate(int number)` 成功写入 `manualOverride` 时，向左侧有效前序非标点/非数字格位回溯提取紧邻一个有效前驱词元（取其 `!manualOverride.isEmpty() ? manualOverride : originalToken`），并仅当目标词元有效（非空、非纯数字、非标点）时同步调用 `m_userLexiconStore->recordSelection(prevToken, selectedSurface)`。
  - 若活跃词元位于句首或前驱仅是标点/数字（无有效前驱），传入空前驱仅记录 `user_unigram` 而跳过 `user_bigram`。
- **Rationale**:
  - 即时触发令用户在单次长句或连续词组输入中能立刻感受后续句子的上下文自适应效果，无需强制等待按回车清空整句，也杜绝了未被用户选中的原始拼写或标点混入搭配库。
- **Alternatives considered**:
  - 仅在 `confirmWorkbench()` / Enter 提交时批量遍历整句学习：如果用户中途按了空格继续输入第 2 个词时还没提交，即时搭配无法在当次输入中体现，且测试体验较钝，已否决。

---

## 6. 设置界面管控与双端记忆共享

- **Decision**:
  - `SessionController` 新增只读属性 `Q_PROPERTY(int userLexiconEntryCount READ userLexiconEntryCount NOTIFY userLexiconChanged)`、槽函数 `Q_INVOKABLE void clearUserLexiconMemory()` 与信号 `void userLexiconChanged()`；同步增加依赖注入方法 `setUserLexiconStore(...)` 与 `setContextReranker(...)` 方便测试注入临时目录库。
  - `bootstrapPlatformDefaults()` 统一实例化生产级共享 `UserLexiconStore`（连接约定 `user_lexicon.sqlite3` 与加载可选 `static-bigrams.tsv`）与 `StatisticalContextReranker`。
  - `SettingsPanel.qml` 在“学习提示气泡”开关之后增加“个人选词记忆（已学习 N 条）”说明行及“清空选词记忆”按钮。
  - 因 macOS IMKit 守护进程服务端（`UnixDomainSocketServer`）直接持有并调用统一 `SessionController`，两端天然共用同一个 `UserLexiconStore` 与 `StatisticalContextReranker` 实例及同一数据库文件，无需对 IPC 协议与 Swift 前端做任何改动。
- **Rationale**:
  - 改动最小化且保证桌面工作台与 macOS 系统输入法实时共享学习效果、清空操作即时双端生效。
- **Alternatives considered**:
  - 修改 IPC 协议将清库指令或统计数据同步给 Swift 端：完全冗余，核心状态本就在单一 C++ 守护进程内托管，已否决。
