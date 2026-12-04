# Implementation Plan: 保持精简静态表并基于 `8105` 单字表实现免空格多字 DP 切分

**Branch**: `019-unspaced-dp-segmentation` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/019-unspaced-dp-segmentation/spec.md)  
**Input**: Feature specification from `/specs/019-unspaced-dp-segmentation/spec.md`

## Summary

在严格保持 `018` 随包精简静态词表（全拼 `8105` + Top 10 万词、国罗+部首 `8105` + Top 3 万词、小鹤 `8105` + Top 3 万动态派生）与零新增词表/Trie 内存的前提下，为现有 `PinyinTrie` 新增零拷贝前缀边枚举 `findPrefixEdges()`，新建纯 C++ Unigram 动态规划切分器 `UnspacedDpSegmenter`，使 **国罗+部首** 与 **全拼**（仅 Top 1–3 条供手动消歧、永不自动直出）在未精确命中静态词表时均可免空格连打任意多字词、人名与短语；并把**去重后唯一表面汉字**的国罗 DP 切分安全接入 `018` 的分隔符零歧义自动直出机制。

## Technical Context

**Language/Version**: C++20、CMake 3.21+（零新增第三方库与词库资源变更）  
**Primary Dependencies**: 仅使用标准库（`<algorithm>`、`<cmath>`、`<string_view>`、`<unordered_set>`、`<vector>`）与既有 `babel_core`（Qt6Core 仅在 `PinyinLattice`/`FastCorrector` 已有边界保持）  
**Storage**: 无磁盘存储或表结构变更（100% 复用 `018` 已有随包 `PinyinTrie` 与 `dictionary.sqlite3`）  
**Testing**: GoogleTest / CTest（新增 `UnspacedDpSegmenterTest`；扩展 `PinyinTrieTest`、`FastCorrectorTest`、`FastCorrectorRealDictionaryPerformanceTest`；按已审计边界更新 `IpcProtocolTest` 零命中探针）  
**Target Platform**: macOS 与既有 CMake 跨平台构建目标  
**Project Type**: 桌面端混合输入法（聚焦 `babel/src/fastpath/` 极小手术式增量）  
**Performance Goals**: 真实随包精简词库下 2–16 字连写串单次 `buildLattice()` + DP 切分 `< 8 ms`；超长异常串 `< 2 ms` 内安全退出  
**Constraints**:  
- 静态随包词库与 `dicts/` 零改动；  
- 小鹤音形不做任意长免空格连写；全拼 DP 结果绝不自动直出；  
- 保持精确英文第一优先级及 `ExactEnglish > ExactGwoyeu > ExactPinyin > ExactXiaohe > DpGwoyeuSegment > DpPinyinSegment > Prefix...` 秩序；  
- 仅在 100% 首尾完整切分时输出结果，绝不返回半截截断字；  
- 审计并精准维护 `013` 移除连打时期写入的历史测试语义（`FastCorrectorTest:41` 更新为验证恢复全拼 DP、`IpcProtocolTest:210` 改用真零命中探针）。  
**Scale/Scope**: 新增 1 对纯 C++ 文件（`UnspacedDpSegmenter.{h,cpp}`）+ 1 个单元测试文件（`UnspacedDpSegmenterTest.cpp`）；仅小范围修改 `PinyinTrie.{h,cpp}`、`PinyinLattice.h`、`FastCorrector.cpp` 与既有测试文件，不触碰 `SessionController`、`SettingsPanel.qml`、`slowpath/`、`ipc/` 或两类重排器

## Constitution Check

*GATE: Must pass before Phase 0 research. Re-check after Phase 1 design.*

*Language (宪章《语言与文档规范》)：本 plan 及同特性 research/data-model/quickstart/contracts 的说明性文字 MUST 使用简体中文；API/路径/库名等标识符可保留英文。*

### 原则 I–VI 与判定程序核查

| 条款 | 核查结论 | 说明 |
| :--- | :--- | :--- |
| **I. 显式需求是唯一授权范围** | 通过 | 仅实现用户明确授权的：基于现有精简静表 + `8105` 单字表的免空格多字 DP 切分（同时支持国罗+部首与全拼，小鹤除外）、国罗唯一去重 DP 接入分隔符直出，以及对 `013` `"wojintian"` 历史测试的精确对齐更新；不扩表、不做局部选字状态机、不改 UI/设置项。 |
| **II. 未决策不得默认** | 通过 | 两条外部行为分歧（支持国罗+全拼 vs 仅国罗、唯一国罗 DP 是否自动直出）已在 `Session 2026-12-04` 由用户显式选定 `1A`、`2A` 并回写 `spec.md`，无任何 `[NEEDS CLARIFICATION]` 遗留。 |
| **III. 推荐不是批准** | 通过 | 所有设计约束严格锚定 `spec.md` 与用户选定的 `1A`、`2A` 决策。 |
| **IV. 内部细节低摩擦** | 通过 | `PinyinTrie::findPrefixEdges` 签名、`kSegmentPenalty = 20.0` Unigram 对数评分、`kBeamWidth = 4`、`maxResults = 3`、`kMaxPinyinInputLength = 96` / `kMaxGwoyeuInputLength = 160` 经判定程序 (a)–(e) 均为"否"，属内部实现细节，单行记录于下文。 |
| **V. 最小必要修改与实施边界** | 通过 | 零新增第三方依赖、零改动静态词库与 `SessionController`/`SettingsPanel.qml`/`slowpath/`/`ipc/`/重排器；仅极小手术修改 `PinyinTrie`、`PinyinLattice`、`FastCorrector`；对 `FastCorrectorTest:41` 与 `IpcProtocolTest:210` 的变更原因与原测试字典重叠已在 `research.md §5` 充分审计（仅换用真实零命中探针而未放宽任何测试检查能力）。 |
| **VI. 预授权质量基线** | 通过 | 新增边界/异常长度/残缺串/多方案护栏均配套新增 `UnspacedDpSegmenterTest` 及 `FastCorrectorTest` / `FastCorrectorRealDictionaryPerformanceTest` 测试用例。 |

**Post-Design Re-Check（Phase 1 完成后复核）**：`data-model.md` 与 `contracts/unspaced-dp-segmentation-contract.md` 已核查 `StatisticalContextReranker`、`HybridContextReranker` 与 `IpcProtocolTest.cpp:30-48`，确认零静默兼容性风险与零未授权外部改动。

## Project Structure

### Documentation (this feature)

```text
specs/019-unspaced-dp-segmentation/
├── plan.md                                      # 本文件（/speckit-plan 产出）
├── research.md                                  # Phase 0 技术调研与 013 测试审计
├── data-model.md                                # Phase 1 数据模型与常量契约
├── quickstart.md                                # Phase 1 验证与验收手册
├── contracts/
│   └── unspaced-dp-segmentation-contract.md     # Phase 1 DP 切分与直出联动契约
├── checklists/
│   └── requirements.md                          # 16/16 规格检查清单
└── spec.md                                      # 需求规格说明书（Clarified）
```

### Source Code (repository root)

```text
babel/src/fastpath/
├── PinyinTrie.h/.cpp                   # [修改] 新增 PrefixEdge 与零拷贝 findPrefixEdges()
├── UnspacedDpSegmenter.h/.cpp          # [新增] 纯 C++ Unigram 对数评分 DP 切分器与表面去重唯一性判定
├── PinyinLattice.h                     # [修改] CandidateEntry::Source 新增 DpGwoyeuSegment / DpPinyinSegment
└── FastCorrector.cpp                   # [修改] 接入国罗/全拼 DP 合成层排序及国罗唯一 DP 分隔符直出护栏

tests/
├── fastpath/
│   ├── UnspacedDpSegmenterTest.cpp     # [新增] 单字/多字混合、大词优先、唯一表面归并、残缺拒绝、超长阈值退回
│   ├── PinyinTrieTest.cpp              # [修改] 补充 findPrefixEdges 边界与权重排序测试
│   ├── FastCorrectorTest.cpp           # [修改] 更新 013 wojintian 断言验证全拼 DP 合成，新增国罗/全拼 DP、英文防护、唯一 DP 直出与回删测试
│   └── FastCorrectorRealDictionaryPerformanceTest.cpp  # [修改] 增补 30+ 未登录多字串真实库 DP 切分率、延迟 <8ms 与超长串 <2ms 验证
└── ipc/
    └── IpcProtocolTest.cpp             # [修改] 调整 zero-hit 探针避免与 makeImeTestDictionary() 内含 wo+jintian 冲突
```

**Structure Decision**: 将核心动态切分算法独立封装在 `babel/src/fastpath/UnspacedDpSegmenter.{h,cpp}`，避免膨胀 `FastCorrector.cpp`；利用 `babel/src/CMakeLists.txt` 与 `tests/CMakeLists.txt` 的自动扫描能力，无需修改任何 CMakeLists 构建清单或随包资源。

## Design Decisions & Internal Details

以下内部细节经宪章《判定程序》(a)–(e) 核查均不改变外部可观察契约、公共界面、数据模型或产生额外成本（均为“否”）：

- **评分公式**：使用 $\sum (\ln(\max(0, w) + 1) - 20.0)$ 使每切 1 片固定扣惩罚 `> 2.5`，天然满足“最少词片 + 最高语料权重”；每条边截取前 `3` 个单字与前 `3` 个词组，每位置 Beam 宽度 `kBeamWidth = 4`。
- **防重叠约束**：仅保留 `segmentCount >= 2` 的 DP 路径，避免与静态精确 `[0, len)` 条目重复；每个方案最多向格位输出 `maxResults = 3` 条互异 `surfaceForm` 结果。
- **零拷贝遍历**：`PinyinTrie::findPrefixEdges()` 使用 `std::string_view` 索引遍历 `m_fullRoot`，无子串堆分配；防卡顿长度上限为 `kMaxPinyinInputLength = 96`、`kMaxGwoyeuInputLength = 160`。
- **表面唯一性判定**：国罗 DP 合并相同拼接 `surfaceForm`（如多拆法得到同串）后再置 `hasMultipleDistinctSurfaces`，并在全拼+国罗同时开启时把 `DpPinyinSegment` 表面也纳入跨方案异字阻断集合。

## Verification Plan

1. **重新配置并编译**：清理过期 `latest.log`，执行 `cmake build/macos && cmake --build build/macos --parallel 8`（自动发现 `UnspacedDpSegmenter` 与 `UnspacedDpSegmenterTest`）。
2. **全量与专项 CTest**：运行 `ctest --test-dir build/macos -C Debug --output-on-failure` 确保全部用例（`125+` 项）100% PASS，并针对性运行 `UnspacedDpSegmenterTest`、`PinyinTrieTest`、`FastCorrectorTest`、`FastCorrectorRealDictionaryPerformanceTest`、`IpcProtocolTest` 专项 `-V` 验证 `SC-001`–`SC-004`。
3. **边界检查**：核查 `git diff --stat babel/content/dictionaries/ dicts/ babel/src/session/ babel/src/slowpath/ babel/src/ipc/ babel/content/SettingsPanel.qml` 为空。

## Complexity Tracking

> 无宪法原则违背项，无需额外复杂性豁免。
