# Tasks: 保持精简静态表并基于 `8105` 单字表实现免空格多字 DP 切分

**语言（宪章《语言与文档规范》）**：本文档所有任务说明与阶段注释均使用简体中文撰写；文件名、类名、函数名、变量名及路径标识符保留英文。

**Input**: Design documents from `/specs/019-unspaced-dp-segmentation/`
**Prerequisites**: [plan.md](file:///Users/Larry/Projects/pnnh/babel/specs/019-unspaced-dp-segmentation/plan.md) (required), [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/019-unspaced-dp-segmentation/spec.md) (required for user stories), [research.md](file:///Users/Larry/Projects/pnnh/babel/specs/019-unspaced-dp-segmentation/research.md), [data-model.md](file:///Users/Larry/Projects/pnnh/babel/specs/019-unspaced-dp-segmentation/data-model.md), [contracts/unspaced-dp-segmentation-contract.md](file:///Users/Larry/Projects/pnnh/babel/specs/019-unspaced-dp-segmentation/contracts/unspaced-dp-segmentation-contract.md), [quickstart.md](file:///Users/Larry/Projects/pnnh/babel/specs/019-unspaced-dp-segmentation/quickstart.md)

**Tests**: 本特性明确包含单元测试、集成测试与真实随包词库性能回归验证（见 `quickstart.md` 与 `plan.md`），对应测试任务按所属阶段内聚落盘并纳入依赖闭环。

**Organization**: 严格按基础核心层、各用户故事（US1 → US2 → US3）与收尾验证组织阶段，确保每个故事可独立实现、编译与验证；依托 [babel/src/CMakeLists.txt](file:///Users/Larry/Projects/pnnh/babel/babel/src/CMakeLists.txt) 与 [tests/CMakeLists.txt](file:///Users/Larry/Projects/pnnh/babel/tests/CMakeLists.txt) 的 `file(GLOB_RECURSE ... CONFIGURE_DEPENDS)` 自动扫描机制，新增源码与 `*Test.cpp` 只需在验证阶段重新配置 `cmake build/macos`，无需手动修改 `CMakeLists.txt`。

## Format: `[ID] [P?] [Story] Description`

- **[P]**: 可并行执行（操作独立文件、无未完成的前置依赖）
- **[Story]**: 对应 `spec.md` 中的用户故事标识（`US1`、`US2`、`US3`）
- 所有任务描述均包含精确的仓库相对路径，便于按计划手术式实施

---

## Phase 1: Foundational (Blocking Prerequisites)

**Purpose**: 提供 `UnspacedDpSegmenter` 与候选格位所必需的零拷贝 Trie 前缀边遍历接口、切分数据结构与候选来源枚举。本阶段完成后，各用户故事方可接入 `FastCorrector` 与测试套件。

**⚠️ CRITICAL**: 在完成 `T001`–`T003` 前，不得进入 Phase 2–4 的 `FastCorrector` 接入与行为验证。

- [X] T001 在 [babel/src/fastpath/PinyinTrie.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/PinyinTrie.h) 与 [babel/src/fastpath/PinyinTrie.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/PinyinTrie.cpp) 中新增 `PrefixEdge` 结构体及零拷贝遍历函数 `findPrefixEdges(std::string_view text, std::size_t startPos, std::size_t maxPerEdgeChars = 3, std::size_t maxPerEdgeWords = 3)`，沿 `m_fullRoot` 单遍扫描并返回按词频降序截断的 `(endPos, chars, words)` 边集合（严格保持既有 `queryByFullPinyin`、`queryPrefixSplit`、`queryExactFullPinyin` 语义不变）
- [X] T002 [P] 在 [babel/src/fastpath/PinyinLattice.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/PinyinLattice.h) 的 `CandidateEntry::Source` 枚举中新增 `DpGwoyeuSegment` 与 `DpPinyinSegment` 两项，明确位于精确层之后、渐进前缀层之前
- [X] T003 [P] 新建纯 C++ 动态规划切分器 [babel/src/fastpath/UnspacedDpSegmenter.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/UnspacedDpSegmenter.h) 与 [babel/src/fastpath/UnspacedDpSegmenter.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/UnspacedDpSegmenter.cpp)（由 `babel/src/CMakeLists.txt` `GLOB_RECURSE` 自动纳入 `babel_core`），实现 `SegmentCandidate`、`SegmentResult`、长度阈值常量（`kMaxPinyinInputLength = 96`、`kMaxGwoyeuInputLength = 160`、`kSegmentPenalty = 20.0`、`kBeamWidth = 4`、`kDefaultMaxResults = 3`）、Unigram 对数评分 DP、`segmentCount >= 2` 约束、100% 首尾全覆盖检查、按拼接 `surfaceForm` 去重排序及 `hasMultipleDistinctSurfaces` 判定

**Checkpoint**: `PinyinTrie::findPrefixEdges`、`CandidateEntry::Source` 增量与独立 `UnspacedDpSegmenter` 模块均就绪，可并行推进各用户故事接入。

---

## Phase 2: User Story 1 - 国罗+部首基于 `8105` 单字表的免空格多字动态切分 (Priority: P1) 🎯 MVP

**Goal**: 在启用国语罗马字+康熙部首后缀且静态 Top 3 万词表未精确命中时，依托既有 `8105` 零重码单字表与精简词表执行 100% 全覆盖动态规划切分，按“更大已收录词块、更少词片数、更高累计词频”优先输出拆解汉字序列，同时绝不返回半截残缺错字，也不扰动已有精确命中与短前缀联想秩序。

**Independent Test**: 启用国罗+部首，通过 `UnspacedDpSegmenterTest`、`PinyinTrieTest` 与 `FastCorrector` 单元测试验证多字未登录词/人名/短语的完整切分、大词优先于散字、同表面路径归并、残缺前缀拒绝与 `findPrefixEdges` 边界行为。

### Implementation for User Story 1

- [X] T004 [US1] 修改 [babel/src/fastpath/FastCorrector.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.cpp)，当 `enableGwoyeuRadicals == true` 且静态国罗精确命中为空时，对小写词元调用 `UnspacedDpSegmenter::segment(m_gwoyeuTrie, lowerToken, kMaxGwoyeuInputLength, 3)`，将结果以 `DpGwoyeuSegment` 写入候选列表并展示 `"<拆词国罗序列> <目标汉字>"`、执行 `seenSurfaces` 去重
- [X] T005 [P] [US1] 新建 [tests/fastpath/UnspacedDpSegmenterTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/fastpath/UnspacedDpSegmenterTest.cpp)（由 `tests/CMakeLists.txt` `GLOB_RECURSE CONFIGURE_DEPENDS` 自动注册）测试多字混合切分、大词优于散字、`segmentCount >= 2` 防重叠、同汉字表面归并、残缺尾片返回空与超长阈值 `O(1)` 退回；同步扩展 [tests/fastpath/PinyinTrieTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/fastpath/PinyinTrieTest.cpp) 验证 `findPrefixEdges` 越界/空树、权重降序截断及对原查询方法零干扰

**Checkpoint**: User Story 1（MVP）可独立编译并通过 `PinyinTrieTest`、`UnspacedDpSegmenterTest` 与国罗 DP 基础测试验证。

---

## Phase 3: User Story 2 - 切分方案覆盖范围控制与全拼长串未登录回退 (Priority: P1)

**Goal**: 落实已澄清决策 `1A`：在支持国罗+部首之外，一并恢复全拼对未收录于 Top 10 万静表的连续多字长串（依托 `8105` + Top 10 万静表）执行 DP 切分，每个词元仅返回最优 Top 1–3 条代表性合成候选（`DpPinyinSegment`）供手动选词；严格排除小鹤音形免空格连打，并精确对齐 `013` 遗留的 `"wojintian"` 历史测试探针。

**Independent Test**: 开启/关闭对应方案开关测试超纲连续拼音长串（含 `"wojintian"`）返回 Top 1–3 条 `DpPinyinSegment`（排序位于 `DpGwoyeuSegment` 与前缀层之间）、小鹤长串零 DP 输出、方案关闭零泄漏以及 IPC 零命中协议提示保持正常。

### Implementation for User Story 2

- [X] T006 [US2] 修改 [babel/src/fastpath/FastCorrector.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.cpp)，在 `enablePinyin == true` 且静态全拼无精确命中时接入 `UnspacedDpSegmenter::segment(m_trie, lowerToken, kMaxPinyinInputLength, 3)` 生成 `DpPinyinSegment` 候选（格式 `"<拆词拼音序列> <目标汉字>"`），显式确保 `m_xiaoheTrie` 不调用 DP，并固化层级顺序 `ExactEnglish > ExactGwoyeu > ExactPinyin > ExactXiaohe > DpGwoyeuSegment > DpPinyinSegment > Prefix...` 与全局 `seenSurfaces` 去重
- [X] T007 [P] [US2] 按 `research.md §5` 审计结论精准更新两处受全拼 DP 恢复影响的既有测试：在 [tests/fastpath/FastCorrectorTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/fastpath/FastCorrectorTest.cpp) 的 `RemovesBacktickGuidedSyntaxMultiSyllableSplitAbbrevAndProximityFallback` 用例中将 `"wojintian"` 更新为验证 `DpPinyinSegment` 命中 `"wo jintian 我今天"`（保留反引号/`jt`/`hqo` 断言不变）；在 [tests/ipc/IpcProtocolTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/ipc/IpcProtocolTest.cpp) 的 `UnixDomainSocketServerZeroHitHintTwoStageEscapeAndNumericEntryWork` 用例中将零命中探针从与 `makeImeTestDictionary()` 词表冲突的 `"wojintian"` 替换为真实全库零命中探针 `"xyzqwert"`

**Checkpoint**: User Story 1 与 User Story 2 全部生效，国罗+全拼 DP 层级隔离与小鹤排除可独立验证通过。

---

## Phase 4: User Story 3 - 英文保护、零歧义直出边界与实时性能约束 (Priority: P2)

**Goal**: 守住高频/生僻英文单词默认保留底线；按决策 `2A` 将未登录国罗+部首的唯一去重 DP 结果接入分隔符自动直出（仅在无英文冲突、无跨方案异字冲突且“无歧义编码自动转写”开启时生效，编辑中及回删还原原字母，全拼 DP 永不直出）；并在真实随包精简词库上验证 `SC-001`–`SC-004` 切分覆盖率与 `< 8 ms` / `< 2 ms` 延迟。

**Independent Test**: 运行 `FastCorrectorTest`（中英混输、`ExactEnglish` 压过 DP、唯一国罗 DP 空格/标点直出与退格还原、多路径/跨方案异字/全拼 DP 禁直出、小鹤排除）与 `FastCorrectorRealDictionaryPerformanceTest`（30+ 未登录多字词切分 100% 命中与毫秒级耗时的真实基准）。

### Implementation for User Story 3

- [X] T008 [US3] 修改 [babel/src/fastpath/FastCorrector.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.cpp)，完善分隔符零歧义直出与英文/跨方案冲突联动逻辑：当静态国罗未命中且 `dpGwoyeu.candidates` 非空时将其全部 `surfaceForm` 写入 `allChineseExactSurfaces` 并置 `hasAuxExactHit = true`；若全拼 `dpPinyin.candidates` 非空则仅写入 `allChineseExactSurfaces` 以参与跨方案异字阻断（**绝不置 `hasAuxExactHit`**），保证仅在 `allowAutoResolve && autoResolveUnambiguous && (enableGwoyeuRadicals || enableXiaohe) && !m_commonEnglishWords.contains(lowerToken) && hasAuxExactHit && allChineseExactSurfaces.size() == 1u` 时写入 `cell.autoResolvedSurface`
- [X] T009 [P] [US3] 扩展 [tests/fastpath/FastCorrectorTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/fastpath/FastCorrectorTest.cpp)（覆盖可切分高频/生僻英文词保持策略 A 原文不变、国罗唯一 DP 空格/标点自动直出及退格无缝恢复原字母、国罗多路径歧义/全拼 DP/跨方案异字不直出、小鹤超长排除与 2–6 字母短前缀秩序不变）与 [tests/fastpath/FastCorrectorRealDictionaryPerformanceTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/fastpath/FastCorrectorRealDictionaryPerformanceTest.cpp)（加载真实随包精简词库验证 30+ 未登录多字词/人名/含 `xian`/`fangan` 边界歧义短语 100% DP 切分成功、2–16 字连写 `< 8 ms`、长度超限 `> 96`/`> 160` 及含乱码超长异常串 `< 2 ms` 安全退回）

**Checkpoint**: 所有 3 个用户故事完整闭环，英文优先、全拼不直出、国罗唯一直出与真实规模延迟全部满足 `SC-001`–`SC-004`。

---

## Phase 5: Polish & Cross-Cutting Verification

**Purpose**: 全量重新配置构建、执行完整 CTest 回归套件与专项 `-V` 验证，确认 `018` 随包静态词表、UI/配置层与无关模块严格零改动。

- [X] T010 清理可能阻断签名的 `build/macos/babel/Debug/Babel.app/Contents/MacOS/latest.log`，运行 `cmake build/macos && cmake --build build/macos --parallel 8` 触发新测试与新源码发现，执行全量 `ctest --test-dir build/macos -C Debug --output-on-failure` 确保全部用例 100% PASS，并针对性运行 `ctest --test-dir build/macos -C Debug -R 'UnspacedDpSegmenterTest|PinyinTrieTest|FastCorrectorTest|FastCorrectorRealDictionaryPerformanceTest|IpcProtocolTest|SessionControllerTest' -V`
- [X] T011 按 [specs/019-unspaced-dp-segmentation/quickstart.md](file:///Users/Larry/Projects/pnnh/babel/specs/019-unspaced-dp-segmentation/quickstart.md) 逐项核查 `SC-001`–`SC-004` 与不变边界（运行 `git diff --stat babel/content/dictionaries/ dicts/ babel/src/session/ babel/src/slowpath/ babel/src/ipc/ babel/content/SettingsPanel.qml` 确认无任何非授权变更），确认 [specs/019-unspaced-dp-segmentation/tasks.md](file:///Users/Larry/Projects/pnnh/babel/specs/019-unspaced-dp-segmentation/tasks.md) 完成标记全部落盘

---

## Dependencies & Execution Order

### Phase Dependencies

- **Foundational (Phase 1)**: 无前置阻塞；`T002` 与 `T003` 可在 `T001` 启动的同时并行设计数据结构，但 `T003` 编译链接依赖 `T001`（`PinyinTrie::PrefixEdge` 与 `findPrefixEdges` 声明）
- **User Story 1 (Phase 2 - P1 🎯 MVP)**: 依赖 Phase 1（`T001`–`T003`）；`T005` 的 `PinyinTrieTest` 部分依赖 `T001`，`UnspacedDpSegmenterTest` 依赖 `T001`+`T003`，编写时可与 `T004` 并行
- **User Story 2 (Phase 3 - P1)**: 依赖 `T004` 完成对 [babel/src/fastpath/FastCorrector.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.cpp) 的国罗 DP 接入；`T007`（测试文件修改）可与 `T006` 并行编辑，并在汇总编译时联调验证
- **User Story 3 (Phase 4 - P2)**: 依赖 `T006` 在 [babel/src/fastpath/FastCorrector.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.cpp) 就位全拼 DP 路径后进行直出与冲突联动（`T008`）；`T009` 可与 `T008` 并行编写测试断言
- **Polish (Phase 5)**: 依赖 `T001`–`T009` 全部完成后统一运行 `cmake build/macos`、全量 CTest 与边界核查

### User Story Dependencies

- **User Story 1 (P1)**: 仅依赖 Phase 1，完全独立于 US2 / US3，可作为首个可交付增量（MVP）
- **User Story 2 (P1)**: 序列化叠加在 [babel/src/fastpath/FastCorrector.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.cpp) 的候选填充阶段，不破坏 US1 行为
- **User Story 3 (P2)**: 依赖 US1 与 US2 提供的 `dpGwoyeu` 与 `dpPinyin` 切分表面集合以完成唯一直出与跨方案异字阻断

### Parallel Opportunities

- **Phase 1 并行**：在明确 `PrefixEdge` 与 `SegmentResult` 签名后，可同时开展 `T001`（`PinyinTrie`）、`T002`（`PinyinLattice.h`）与 `T003`（`UnspacedDpSegmenter`）编写
- **同故事内并行**：`T004` 与 `T005`（US1）、`T006` 与 `T007`（US2）、`T008` 与 `T009`（US3）均作用于互不重叠的 `src/` 与 `tests/` 文件，可并行推进

---

## Parallel Example: Foundational & Each Story

```text
# Phase 1 并行推进基础构件：
T001: babel/src/fastpath/PinyinTrie.h/.cpp          (PrefixEdge + findPrefixEdges)
T002: babel/src/fastpath/PinyinLattice.h            (DpGwoyeuSegment / DpPinyinSegment)
T003: babel/src/fastpath/UnspacedDpSegmenter.h/.cpp (Unigram DP 切分核心)

# User Story 1 (MVP) 源码与测试并行：
T004: babel/src/fastpath/FastCorrector.cpp          (接入 DpGwoyeuSegment)
T005: tests/fastpath/UnspacedDpSegmenterTest.cpp + PinyinTrieTest.cpp

# User Story 2 源码与测试并行：
T006: babel/src/fastpath/FastCorrector.cpp          (接入 DpPinyinSegment + 小鹤排除)
T007: tests/fastpath/FastCorrectorTest.cpp + tests/ipc/IpcProtocolTest.cpp

# User Story 3 直出护栏与真实库性能测试并行：
T008: babel/src/fastpath/FastCorrector.cpp          (唯一国罗 DP 分隔符直出联动)
T009: tests/fastpath/FastCorrectorTest.cpp + FastCorrectorRealDictionaryPerformanceTest.cpp
```

---

## Implementation Strategy

### MVP First (Phase 1 + User Story 1)

1. 完成 **Phase 1 (Foundational)**：`T001`–`T003`，打通零拷贝前端遍历与通用纯 C++ DP 切分引擎
2. 完成 **Phase 2 (User Story 1)**：`T004`–`T005`，率先在国罗+部首上验证 `8105` 单字 + Top 3 万静态词表的免空格多字 DP 切分
3. **验证检查点**：运行 `cmake build/macos && cmake --build build/macos --parallel 8`，执行 `UnspacedDpSegmenterTest` 与 `PinyinTrieTest` 确认核心算法与排序语义无误

### Incremental Delivery

1. 交付 **Phase 3 (User Story 2)**：`T006`–`T007` 接入全拼未登录长串 `DpPinyinSegment`、严格排除小鹤，并同步更新两处 `013` 历史测试断言
2. 交付 **Phase 4 (User Story 3)**：`T008`–`T009` 接入国罗唯一 DP 分隔符自动直出、验证英文优先与真实随包词库 `< 8 ms` / `< 2 ms` 性能指标
3. 完成 **Phase 5 (Polish)**：`T010`–`T011` 运行全量 CTest 与边界 `git diff` 核查，最终零遗漏收口
