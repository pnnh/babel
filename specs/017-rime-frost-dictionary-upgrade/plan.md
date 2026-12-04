# Implementation Plan: 随包中文拼音词库升级至白霜拼音（1.0.6）

**Branch**: `017-rime-frost-dictionary-upgrade` | **Date**: `2026-12-04` | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/017-rime-frost-dictionary-upgrade/spec.md)

**Input**: Feature specification from `/specs/017-rime-frost-dictionary-upgrade/spec.md`

## Summary

将随包分发的中文拼音核心资产整体从雾凇拼音切换为 `temp/rime-frost-1.0.6/cn_dicts/` 下的白霜拼音 `1.0.6` 原生核心三表（`8105.dict.yaml` 规范简体 `8,139` 字 + `base.dict.yaml` 与 `ext.dict.yaml` 共 `599,846` 词，`16.8 MB`），在淘汰 `31.6 万` 旧雾凇废词并引入 `ext` 真实 7.45 亿语料权重梯度（`1–220,490`）的同时，精简词条总量 `31.8%`、文本体积 `38.2%`；补齐随包词库版本标记（`.bundled-dict-version = "rime-frost-1.0.6"`）与旧版 `dictionary.sqlite3` 干净删除重建链路，确保旧环境（含本机）升级后自动抹除老词库索引并保留 `user_lexicon.sqlite3` 等用户数据；同步更新 Qt 资源清单、GPL-3.0 `LICENSE-rime-frost.txt`/`NOTICE-rime-frost.txt` 与 [SettingsPanel.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/SettingsPanel.qml) 致谢文案，并保持 [dicts/](file:///Users/Larry/Projects/pnnh/babel/dicts/README.md) 衍生方案目录与既有一/二路线重排完全不动。

## Technical Context

**Language/Version**: C++23（`DictionaryPaths`、`RimeDictLoader`、`SessionController`、`main.cpp`）、CMake（Qt 资源打包清单）、QML / Qt 6（`SettingsPanel.qml`）

**Primary Dependencies**: Qt6 (`Core`, `Qml`, `Quick`)、`unofficial-sqlite3`、`spdlog`、`std::filesystem`（零新增第三方库，零代码外脚本依赖）

**Storage**: 随包 `.dict.yaml`（内嵌 Qt 资源 → `<AppData>/dictionaries/`）、版本号哨兵文件 `.bundled-dict-version`、本地只读检索索引 `dictionary.sqlite3`（升级版本变化时整体重建）；与 `user_lexicon.sqlite3` 严格隔离

**Testing**: GoogleTest + CTest（扩展 [RimeDictLoaderTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/fastpath/RimeDictLoaderTest.cpp) 验证版本同步与升级索引清理保留记忆、扩展 [FastCorrectorRealDictionaryPerformanceTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/fastpath/FastCorrectorRealDictionaryPerformanceTest.cpp) 校验真实白霜 1.0.6 规模与 `<15ms` 性能）

**Target Platform**: macOS（保持纯标准 C++ / Qt 跨平台路径兼容）

**Project Type**: 跨平台 C++/Qt6 桌面应用 + macOS IMKit 守护进程（双端共用单一 `SessionController` 与 `<AppData>/dictionary.sqlite3`）

**Performance Goals**: 真实白霜 1.0.6 全量词库（约 `60.8 万` 条目）端到端 `FastCorrector::buildLattice()` 延迟严格保持 `<15ms`；已部署一致版本冷启动零文件拷贝开销

**Constraints**: 仅纳入 `8105` + `base` + `ext`（排除 `41448`/`GB18030-2022`/`cn_dicts_cell`/`tencent`）；零权重（`0.0`）词条安全兼容；重建索引绝不触碰 `user_lexicon.sqlite3`、`common-english-words.txt`、`static-bigrams.tsv` 及用户自放 `.dict.yaml`；`dicts/` 目录零改动

**Scale/Scope**: 替换 3 个 `.dict.yaml` 数据文件、替换 2 个 GPLv3 署名/许可文件、修改 6 个工程源码/测试文件（`babel/CMakeLists.txt`、`babel/main.cpp`、`DictionaryPaths.{h,cpp}`、`RimeDictLoader.{h,cpp}`、`SessionController.cpp`、`SettingsPanel.qml`）及更新 2 个测试文件

## Constitution Check

*GATE: Must pass before Phase 0 research. Re-check after Phase 1 design.*

*Language (宪章《语言与文档规范》)：本 plan 及同特性 research/data-model/quickstart/contracts 的说明性文字 MUST 使用简体中文；API/路径/库名等标识符可保留英文。*

对照 [.specify/memory/constitution.md](file:///Users/Larry/Projects/pnnh/babel/.specify/memory/constitution.md) 原则 I–VI 与《判定程序》(a)–(e) 逐项校验：

1. **原则 I（显式需求是唯一授权范围）**：白霜 `8105+base+ext` 整体替换、自动删库重建、保留衍生 `dicts/` 目录以及 GPLv3 合规署名更新均直接对应用户第 1–4 项明确拍板与 [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/017-rime-frost-dictionary-upgrade/spec.md) `FR-001`–`FR-007`；不顺带合并词库或修改码表生成脚本。✅
2. **原则 II（未决策不得默认）**：对实现细节逐条执行《判定程序》(a)–(e)：
   - 外部可观察词库来源、简体单字范围、旧索引重建与衍生码表冻结均由用户直接决定 → **(a) 否**；
   - `dictionary_entry` SQLite 表结构、`user_lexicon.sqlite3` 表结构、`RimeDictLoader` 既有三列 TSV 解析契约均 100% 不变 → **(b) 否**；
   - 重建过程严格隔离用户个人记忆库、英文词表、静态二元表与用户自定义词库，全流程本地离线且完全遵守 GPL-3.0 随包分发要求 → **(c) 否**；
   - 零新增第三方依赖 → **(d) 否**；
   - 词条量与文本体积减少 >30%，冷启动、内存与候选检索速度正向提升或持平 → **(e) 否**。
   - **内部默认细节单行记录**（依据原则 IV）：随包版本标记采用纯文本 `<AppData>/dictionaries/.bundled-dict-version` 写入 `"rime-frost-1.0.6"`；删除旧索引时连同 `-wal` 与 `-shm` 伴生文件一并清理，并在成功写盘后才写回版本哨兵。✅
3. **原则 III（推荐不是批准）**：所有关键选型（`1=A`、`2=A`、`3=直接重建`、`4=dicts/保持不变`）均经用户逐项书面拍板批准。✅
4. **原则 IV（内部细节低摩擦）**：上述哨兵文件名与 WAL/SHM 清理顺序属内部工程细节，已在 [research.md](file:///Users/Larry/Projects/pnnh/babel/specs/017-rime-frost-dictionary-upgrade/research.md) 与 [data-model.md](file:///Users/Larry/Projects/pnnh/babel/specs/017-rime-frost-dictionary-upgrade/data-model.md) 清晰记录。✅
5. **原则 V（最小必要修改）**：`PinyinTrie`、`FastCorrector`、`UserLexiconStore`、`StatisticalContextReranker`、`HybridContextReranker`、`slowpath/`、`ipc/`、`macos/`、`Main.qml` 与 `dicts/` 均保持零改动。✅
6. **原则 VI（预授权质量基线）**：将在 `RimeDictLoaderTest` 补充版本同步与升级清库隔离单测，并在 `FastCorrectorRealDictionaryPerformanceTest` 校验全量白霜真实词库加载、`ext` 词频生效、废词消除与 `<15ms` 延迟基线。✅

**门禁结论**：PASS（无违例，无 `[NEEDS CLARIFICATION]`）。

## Project Structure

### Documentation (this feature)

```text
specs/017-rime-frost-dictionary-upgrade/
├── spec.md                                            # 需求规格（已完成）
├── checklists/
│   └── requirements.md                                # 规格质量检查单（16/16 PASS）
├── plan.md                                            # 本文件（/speckit-plan 产出）
├── research.md                                        # Phase 0 量化对比与兼容性验证
├── data-model.md                                      # Phase 1 资产清单、路径常量与版本同步接口
├── quickstart.md                                      # Phase 1 编译、清理本机旧库与验收场景
└── contracts/
    └── bundled-dictionary-upgrade-contract.md         # Phase 1 部署同步、用户数据隔离与 GPLv3 契约
```

### Source Code (repository root)

```text
babel/
├── CMakeLists.txt                                     # [修改] DICTIONARY_SOURCES 切换为 LICENSE-rime-frost.txt / NOTICE-rime-frost.txt
├── main.cpp                                           # [修改] deployBundledDictionariesIfNeeded() 按版本号覆盖部署并触发旧索引重置
├── content/
│   ├── SettingsPanel.qml                              # [修改] 底部致谢文案更新为 gaboolic/rime-frost（1.0.6，GPLv3）
│   └── dictionaries/
│       ├── 8105.dict.yaml                             # [替换] 拷贝自 temp/rime-frost-1.0.6/cn_dicts/8105.dict.yaml
│       ├── base.dict.yaml                             # [替换] 拷贝自 temp/rime-frost-1.0.6/cn_dicts/base.dict.yaml
│       ├── ext.dict.yaml                              # [替换] 拷贝自 temp/rime-frost-1.0.6/cn_dicts/ext.dict.yaml
│       ├── LICENSE-rime-frost.txt                     # [新增] 拷贝自 temp/rime-frost-1.0.6/LICENSE (GPLv3)
│       ├── NOTICE-rime-frost.txt                      # [新增] 白霜 1.0.6 与上游雾凇历史衍生声明
│       ├── LICENSE-rime-ice.txt                       # [删除]
│       ├── NOTICE-rime-ice.txt                        # [删除]
│       └── common-english-words.txt                   # [不变]
└── src/
    ├── fastpath/
    │   ├── DictionaryPaths.h                          # [修改] 新增 kBundledDictionaryVersion、conventionalDictionaryDbPath()、conventionalDictionaryVersionFilePath()
    │   ├── DictionaryPaths.cpp                        # [修改] 实现上述两约定路径
    │   ├── RimeDictLoader.h                           # [修改] 新增 needsBundledDictionarySync()、writeBundledDictionaryVersion()、resetDictionaryIndexDatabase()
    │   ├── RimeDictLoader.cpp                         # [修改] 实现版本对比、版本落盘与 SQLite 索引清理
    │   ├── PinyinTrie.{h,cpp}                         # [不变]
    │   └── FastCorrector.{h,cpp}                      # [不变]
    └── session/
        └── SessionController.cpp                      # [修改] loadProductionDictionaryEntries() 复用 DictionaryPaths::conventionalDictionaryDbPath()

dicts/                                                 # [不变] 国语罗马字与小鹤音形保持原封不动

tests/
└── fastpath/
    ├── RimeDictLoaderTest.cpp                         # [修改] 新增版本检测、旧索引重建清理（不删个人记忆）与零权重条目解析用例
    └── FastCorrectorRealDictionaryPerformanceTest.cpp # [修改] 校验白霜 1.0.6 规模区间（~58–62 万）、ext 权重区分与旧废词清零，且维持延迟要求
```

**Structure Decision**: 将版本比对与索引清理封装为纯 C++ 工具方法放在 `babel/src/fastpath/RimeDictLoader` 与 `DictionaryPaths` 中（便于 GoogleTest 无头单测脱离 `main.cpp` 直接覆盖所有边界），由 `babel/main.cpp` 在启动期统一驱动，最大程度收敛改动范围。

## Complexity Tracking

> 无宪法门禁违例，无需额外复杂度豁免论证。
