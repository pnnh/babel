# Implementation Plan: 随包白霜词库精简 Top 10 万与小鹤音形 / 国罗+部首多方案混输支持

**Branch**: `018-multi-scheme-compact-dict` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/018-multi-scheme-compact-dict/spec.md)  
**Input**: Feature specification from `/specs/018-multi-scheme-compact-dict/spec.md`

## Summary

将随应用分发的白霜 `1.0.6` 全拼词库由 ~60 万条精简为 **`8105` 简体单字 + 按统一 7 亿语料权重截断的前 10 万高频词汇**（覆盖 92.24% 语料权重），同时在中英混输快流引擎中引入 **小鹤音形**（`8105` 鹤形表 + 运行时从主词库按权重取前 3 万词动态派生四码索引，零额外词表文件）与 **国语罗马字+康熙部首后缀**（随包导出 `8105` 单字表 + 白霜权重前 3 万词表，存放于隔离的 `schemes/` 子目录）。在设置页提供三种方案开关（全拼默认开启，小鹤与国罗默认关闭）及“无歧义编码自动转写”开关，并固化 `精确英文 > 精确国罗+部首 > 精确全拼 > 精确小鹤` 优先级与分隔符结束词元时的非英文零歧义快流自动直出机制。

## Technical Context

**Language/Version**: C++20、QML（Qt 6.12.0）、CMake 3.21+、Python 3（仅离线导出随包精简词库脚本）  
**Primary Dependencies**: Qt6 (`Core` / `Gui` / `Widgets` / `Quick` / `QSettings`)、SQLite3 (`unofficial-sqlite3`)、spdlog、GoogleTest（零新增第三方 C++ 依赖）  
**Storage**: SQLite (`dictionary.sqlite3` 增加 `pinyin_syllables` 列随版本同步重建；`user_lexicon.sqlite3` 100% 保留)；`QSettings`（持久化方案开关与自动转写设置）  
**Testing**: GoogleTest / CTest（`RimeDictLoaderTest`、`XiaoheEncoderTest`、`FastCorrectorTest`、`FastCorrectorRealDictionaryPerformanceTest`、`SessionControllerTest`）  
**Target Platform**: macOS（当前主构建/测试平台）及既有 CMake 跨平台架构  
**Project Type**: 桌面端混合输入法（Qt6/QML 工作台 + C++20 `babel_core` 状态机）  
**Performance Goals**: 单次 `buildLattice()` 延迟 `< 5 ms`（精简至 ~10.85 万基础库后显著降低冷启动建表耗时与内存）；设置切换重建轻量内存索引即时响应  
**Constraints**:  
- 高频英文词表优先保护（命中英文词表绝不自动直出汉字）；  
- 升级过程 100% 保留 `user_lexicon.sqlite3`、`common-english-words.txt`、`static-bigrams.tsv` 与用户自放 `.dict.yaml`；  
- 禁止引入声笔飞码、顶功/`aeuio` 选重或跨音节简拼容错；  
- 遵守 GPLv3 / LGPL-3.0 声明履约，并在 `dicts/` 目录保留全量白霜派生码表。  
**Scale/Scope**: 全拼 ~10.85 万条（`8105` + Top 10 万词）；辅助方案（国罗+部首、小鹤）各覆盖 `8105` 单字 + Top 3 万高频词；约 14 个代码/资源/测试文件变更

## Constitution Check

*GATE: Must pass before Phase 0 research. Re-check after Phase 1 design.*

*Language (宪章《语言与文档规范》)：本 plan 及同特性 research/data-model/quickstart/contracts 的说明性文字 MUST 使用简体中文；API/路径/库名等标识符可保留英文。*

### 原则 I–VI 与判定程序核查

| 条款 | 核查结论 | 说明 |
| :--- | :--- | :--- |
| **I. 显式需求是唯一授权范围** | 通过 | 仅覆盖用户明确授权的：白霜 Top 10 万精简、小鹤 Top 3 万动态派生、国罗+部首 `8105` + Top 3 万导出、三方案开关与 `QSettings` 持久化、固定优先级及分隔符零歧义自动直出；未引入声笔飞码或未要求的其他重构。 |
| **II. 未决策不得默认** | 通过 | 两项涉及外部排序与触发时机的决策（全拼在先 vs 小鹤、分隔符结束转写 + 设置页独立开关）已在 `Session 2026-12-04` 由用户显式选定并写入 `spec.md`，当前无任何 `[NEEDS CLARIFICATION]` 遗留。既有结构取值沿用 `DictionaryPaths.h` / `DictionarySchema.h` / `FastCorrector.h` / `SettingsPanel.qml` 现有约定。 |
| **III. 推荐不是批准** | 通过 | 全部技术决策严格来源于用户选定选项（1A、2A 与前置 3 项选择），未把文档推荐当作隐式批准。 |
| **IV. 内部细节低摩擦** | 通过 | `XiaoheEncoder` 类封装、`dictionary_entry.pinyin_syllables` 增量列、`m_xiaoheTrie` / `m_gwoyeuTrie` 内存布局、`cell.autoResolvedSurface`、`schemes/` 隔离目录均按判定程序 (a)–(e) 全部为"否"，作为纯内部细节自主确定并单行记录于下文。 |
| **V. 最小必要修改与实施边界** | 通过 | 零新增第三方依赖（复用 Qt `QSettings` 与现有 `PinyinTrie` / `RimeDictLoader`）；不触碰 `slowpath/`、`ipc/`、`macos/`、`UserLexiconStore`、`StatisticalContextReranker`、`HybridContextReranker` 与已有 `dicts/` 全量码表（仅在 `dicts/scripts/` 新增随包裁剪导出脚本）。 |
| **VI. 预授权质量基线** | 通过 | 新增 `XiaoheEncoder` 与多方案排序/直出逻辑均在任务清单中配置对应单元测试与输入边界校验，未修改或放宽既有断言。 |

**Post-Design Re-Check（Phase 1 完成后复核）**：`data-model.md` 与 `contracts/multi-scheme-input-contract.md` 已逐项对照 `DictionarySchema.h`（将 `pinyinSyllables` 置于末尾保障已有聚合初始化兼容）与 `StatisticalContextReranker.cpp`/`HybridContextReranker.cpp`（基于 `source` 同源分段无需改重排器）完成校验，零违宪、零未决澄清项。

## Project Structure

### Documentation (this feature)

```text
specs/018-multi-scheme-compact-dict/
├── plan.md                                  # 本文件（/speckit-plan 产出）
├── research.md                              # Phase 0 技术调研
├── data-model.md                            # Phase 1 数据与状态模型
├── quickstart.md                            # Phase 1 验证与验收手册
├── contracts/
│   └── multi-scheme-input-contract.md       # Phase 1 多方案与直出接口契约
├── checklists/
│   └── requirements.md                      # 16/16 规格检查清单
└── spec.md                                  # 需求规格说明书（Clarified）
```

### Source Code (repository root)

```text
dicts/
└── scripts/
    └── export_bundled_dicts.py              # [新增] 从 dicts/ 与白霜全量导出随包 Top 10万 + schemes/ Top 3万

babel/
├── CMakeLists.txt                           # [修改] 将 content/dictionaries/schemes/* 连同 LGPL/GPL 说明加入 Qt 资源
├── main.cpp                                 # [修改] deployBundledDictionariesIfNeeded() 同步根目录与 schemes/ 子目录资产
├── content/
│   ├── SettingsPanel.qml                    # [修改] 新增“中文输入方案”三开关 + “无歧义编码自动转写”开关并更新底部署名
│   └── dictionaries/
│       ├── 8105.dict.yaml                   # [更新/保持] 规范 8105 单字全表（由导出脚本校准）
│       ├── base.dict.yaml                   # [修改] 裁剪为统一权重 Top 10万中的基础词部分
│       ├── ext.dict.yaml                    # [修改] 裁剪为统一权重 Top 10万中的扩展词部分
│       ├── NOTICE-rime-frost.txt            # [修改] 注明 Top 10万词频裁剪处理及小鹤/国罗辅助数据许可证来源
│       └── schemes/                         # [新增] 隔离存放辅助方案资源（不进入 RimeDictLoader 根目录扫描）
│           ├── xiaohe_shapes.tsv            # [新增] 8,139 简体单字鹤形辅助码（源自 dicts/xiaohe/data/）
│           ├── gwoyeu_radicals_8105.dict.yaml     # [新增] 源自 dicts/gwoyeu_radicals/（9,474 条）
│           └── gwoyeu_radicals_top30k.dict.yaml   # [新增] 白霜统一权重 Top 3万国罗+部首词表
└── src/
    ├── fastpath/
    │   ├── DictionaryPaths.h/.cpp           # [修改] 版本哨兵升级 "rime-frost-1.0.6-compact-100k"；新增 schemes 子目录与文件辅助路径
    │   ├── DictionarySchema.h/.cpp          # [修改] DictionaryEntry 末尾新增 pinyinSyllables 及表结构列
    │   ├── RimeDictLoader.h/.cpp            # [修改] 保留 pinyinSyllables；同步检查扩及 schemes/ 3 文件；新增纯文件解析辅助
    │   ├── XiaoheEncoder.h/.cpp             # [新增] 纯 C++ 小鹤双拼 + 4 码规则派生与 xiaohe_shapes.tsv 加载器
    │   ├── PinyinLattice.h/.cpp             # [修改] CandidateEntry::Source 扩充；PinyinLatticeCell::autoResolvedSurface 与 effectiveSurface()
    │   └── FastCorrector.h/.cpp             # [修改] 多方案按需 Trie、固定优先级排序、去重及分隔符零歧义直出判定
    └── session/
        └── SessionController.h/.cpp         # [修改] 加载 schemes/ 资产、QSettings 持久化、4 个 Q_PROPERTY、全关闭兜底、rebuildDebugPreviewText() 适配

tests/
├── fastpath/
│   ├── XiaoheEncoderTest.cpp                # [新增] 小鹤双拼/词组规则、Top 3万截断与 8105 鹤形覆盖单元测试
│   ├── RimeDictLoaderTest.cpp               # [修改] 验证 pinyinSyllables 存取及含 schemes/ 的升级重建契约
│   ├── FastCorrectorTest.cpp                # [修改] 验证开关隔离、固定优先级、同码异字保序、英文防护与分隔符直出/回删恢复
│   └── FastCorrectorRealDictionaryPerformanceTest.cpp  # [修改] 验证随包 Top 10万规模（~10.85万）、单次 <5ms 与零词表冗余
└── session/
    └── SessionControllerTest.cpp            # [修改] 验证方案开关持久化默认/联动逻辑、至少一方案开启兜底与工作台分隔符直出流转
```

**Structure Decision**: 延续既有 `babel/src/{fastpath,session}` 与 `tests/{fastpath,session}` 模块分层；辅助方案数据隔离于 `babel/content/dictionaries/schemes/` 子目录，与 `RimeDictLoader::loadDictionaryDirectory()` 顶层非递归扫描解耦；小鹤运行时派生逻辑收敛在独立纯 C++ 类 `XiaoheEncoder` 内，保持 `FastCorrector` 职责清晰。

## Design Decisions & Internal Details

以下内部设计细节经宪章《判定程序》(a)–(e) 核查均为“否”，不改变外部契约或用户未指定行为：

- **内部数据布局**：`DictionaryEntry::pinyinSyllables` 置为末尾默认空串成员，并随版本号升级至 `"rime-frost-1.0.6-compact-100k"` 清库重建（测试旧库补充 `ALTER TABLE` 列迁移）。
- **目录扫描隔离**：利用 `RimeDictLoader::loadDictionaryDirectory()` 的非递归目录遍历特性，将辅助方案文件放置于 `dictionaries/schemes/`，避免仅开启全拼时加载国罗条目。
- **随包文件名保持**：全拼 Top 10 万仍按来源写入 `base.dict.yaml` 与 `ext.dict.yaml`，确保升级部署直接覆写老版本地大词表而不留孤儿文件。
- **按需与共享索引**：`m_gwoyeuTrie`、`m_xiaoheTrie` 复用既有 `PinyinTrie` 类；开启时构建、关闭时置空；设置页切换开关仅重用内存全拼与辅助缓存重建 `FastCorrector` 实例，免于重刷 SQLite。
- **零改动兼容层**：`StatisticalContextReranker` 与 `HybridContextReranker` 已验证基于通用 `source` 连续分段，无需为新增 `CandidateEntry::Source` 枚举改动任何代码。
- **持久化隔离**：`SessionController` 的 `QSettings` 读写支持注入可选配置分组前缀或内存测试替身路径，防止跑单测污染开发者本机默认设置。

## Verification Plan

1. **离线产物导出校验**：运行 `python3 dicts/scripts/export_bundled_dicts.py`，核对根目录全拼 ~10.85 万条目、`schemes/` 三份文件条目与体积。
2. **CMake & 编译构建**：清理 `~/Library/Application Support/Babel/dictionary.sqlite3*` 与旧 `.bundled-dict-version`，重跑 `cmake build/macos && cmake --build build/macos --parallel 8`（确保新资源与 `XiaoheEncoder` 目标编译零错误）。
3. **单元测试与性能基线**：运行 `ctest --test-dir build/macos -C Debug --output-on-failure` 实现 100% PASS，并针对性核查 `XiaoheEncoderTest`、`FastCorrectorTest`、`FastCorrectorRealDictionaryPerformanceTest`（`< 5 ms`）、`RimeDictLoaderTest` 与 `SessionControllerTest`。

## Complexity Tracking

> 无宪法原则违背项，无需额外复杂性豁免。
