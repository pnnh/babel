# Tasks: 国语罗马字音形分离按需形码辅助与词库合理扩充

**语言（宪章《语言与文档规范》）**：本文档所有任务说明与阶段注释均使用简体中文撰写；文件名、类名、函数名、变量名及路径标识符保留英文。

**Input**: Design documents from `/specs/020-gwoyeu-auxiliary-radical/`
**Prerequisites**: [plan.md](file:///Users/Larry/Projects/pnnh/babel/specs/020-gwoyeu-auxiliary-radical/plan.md) (required), [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/020-gwoyeu-auxiliary-radical/spec.md) (required for user stories), [research.md](file:///Users/Larry/Projects/pnnh/babel/specs/020-gwoyeu-auxiliary-radical/research.md), [data-model.md](file:///Users/Larry/Projects/pnnh/babel/specs/020-gwoyeu-auxiliary-radical/data-model.md), [contracts/gwoyeu-auxiliary-radical-contract.md](file:///Users/Larry/Projects/pnnh/babel/specs/020-gwoyeu-auxiliary-radical/contracts/gwoyeu-auxiliary-radical-contract.md), [quickstart.md](file:///Users/Larry/Projects/pnnh/babel/specs/020-gwoyeu-auxiliary-radical/quickstart.md)

**Tests**: 本特性明确包含词表解析与查表单元测试、快流交互测试及真实 10 万国罗词库性能回归验证（见 `quickstart.md` 与 `plan.md`），对应测试任务按所属阶段内聚落盘。

**Organization**: 严格按基础资产与数据结构层、各用户故事（US1 → US2 → US3）及收尾验证组织阶段，确保每个故事可独立实现、编译与验收；依托 [babel/src/CMakeLists.txt](file:///Users/Larry/Projects/pnnh/babel/babel/src/CMakeLists.txt) 与 [tests/CMakeLists.txt](file:///Users/Larry/Projects/pnnh/babel/tests/CMakeLists.txt) 的 `file(GLOB_RECURSE ... CONFIGURE_DEPENDS)` 自动扫描机制，新增源码与 `*Test.cpp` 只需在验证阶段重新配置 `cmake build/macos`。

## Format: `[ID] [P?] [Story] Description`

- **[P]**: 可并行执行（操作独立文件、无未完成的前置依赖）
- **[Story]**: 对应 `spec.md` 中的用户故事标识（`US1`、`US2`、`US3`）
- 所有任务描述均包含精确的仓库相对路径，便于按计划手术式实施

---

## Phase 1: Foundational (Blocking Prerequisites)

**Purpose**: 导出随包音形分离国罗词库（`8105` + Top 10 万纯国罗 + 形码映射表）并更新版本同步机制、嵌入清单、UI 文案，以及建立 `GwoyeuRadicalTable` 与 `SessionController`/`FastCorrector` 注入通道。

**⚠️ CRITICAL**: 在完成 `T001`–`T004` 前，不得进入 Phase 2–4 的 `FastCorrector` 核心匹配与测试编写。

- [X] T001 扩展 [dicts/scripts/export_bundled_dicts.py](file:///Users/Larry/Projects/pnnh/babel/dicts/scripts/export_bundled_dicts.py)（默认 `--gr-top-words 100000`），保持全拼 Top 10 万与小鹤 8105 鹤形不变，将随包国罗资产升级导出为 [babel/content/dictionaries/schemes/gwoyeu_8105.dict.yaml](file:///Users/Larry/Projects/pnnh/babel/babel/content/dictionaries/schemes/gwoyeu_8105.dict.yaml)（9,474 条）、[babel/content/dictionaries/schemes/gwoyeu_top100k.dict.yaml](file:///Users/Larry/Projects/pnnh/babel/babel/content/dictionaries/schemes/gwoyeu_top100k.dict.yaml)（100,000 条）与三列音形映射表 [babel/content/dictionaries/schemes/gwoyeu_radicals.tsv](file:///Users/Larry/Projects/pnnh/babel/babel/content/dictionaries/schemes/gwoyeu_radicals.tsv)（覆盖 `(字, 纯音码)` 精确后缀及源自 `dicts/gwoyeu_radicals/data/{char_kangxi_radical,kangxi_214_suffixes}.tsv` 的 `*` 默认部首兜底），运行脚本生成新资产并删除旧版 `babel/content/dictionaries/schemes/gwoyeu_radicals_8105.dict.yaml` 与 `babel/content/dictionaries/schemes/gwoyeu_radicals_top30k.dict.yaml`
- [X] T002 [P] 更新版本哨兵、随包资源清单、同步清理、署名及设置页文案：在 [babel/src/fastpath/DictionaryPaths.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/DictionaryPaths.h) 与 [babel/src/fastpath/DictionaryPaths.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/DictionaryPaths.cpp) 将 `kBundledDictionaryVersion` 升级为 `"rime-frost-1.0.6-gwoyeu-aux-100k"`，更新 `conventionalGwoyeu8105FilePath`/`conventionalGwoyeuWordsFilePath` 并新增 `conventionalGwoyeuRadicalsFilePath()`；同步更新 [babel/src/fastpath/RimeDictLoader.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/RimeDictLoader.cpp) 的 `needsBundledDictionarySync()` 必需清单、[babel/CMakeLists.txt](file:///Users/Larry/Projects/pnnh/babel/babel/CMakeLists.txt) 的 `DICTIONARY_SOURCES`、[babel/main.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/main.cpp) 的 `kBundledFiles` 与旧 `schemes/gwoyeu_radicals_*` 清理逻辑、[babel/content/dictionaries/NOTICE-rime-frost.txt](file:///Users/Larry/Projects/pnnh/babel/babel/content/dictionaries/NOTICE-rime-frost.txt) 及 [babel/content/SettingsPanel.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/SettingsPanel.qml) L265 方案文案（`"国语罗马字 + 形码辅助（8105单字 + Top 10万词）"`）
- [X] T003 [P] 新建纯 C++ 音形辅助映射表 [babel/src/fastpath/GwoyeuRadicalTable.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/GwoyeuRadicalTable.h) 与 [babel/src/fastpath/GwoyeuRadicalTable.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/GwoyeuRadicalTable.cpp)（由 `babel/src/CMakeLists.txt` `GLOB_RECURSE` 自动纳入 `babel_core`），实现 `parseContent()`、`loadFromFile()`、`isRadicalStartChar()`（13 正交辅音集 `{b,c,d,f,j,k,m,p,s,t,v,x,z}`）、`extractLastUtf8Char()` 与 `lookupSuffix(surfaceForm, pureCode)`（末字最长读音匹配 + `*` 默认部首兜底）
- [X] T004 [P] 扩展 [babel/src/fastpath/FastCorrector.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.h)（构造函数与 `setAuxiliarySchemeData` 末尾追加默认空参 `GwoyeuRadicalTable gwoyeuRadicals = {}`）与 [babel/src/session/SessionController.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.h)、[babel/src/session/SessionController.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.cpp)（新增 `m_gwoyeuRadicals` 成员并在 `ensureAuxiliarySchemeDataLoaded()` 按需加载 `schemes/gwoyeu_radicals.tsv` 注入 `FastCorrector`）

**Checkpoint**: 新版 Top 10 万纯国罗随包资产、`GwoyeuRadicalTable` 模块与加载通道均就绪，可推进用户故事接入。

---

## Phase 2: User Story 1 - 纯国罗词组连写、词库扩充与按需末字形码消歧 (Priority: P1) 🎯 MVP

**Goal**: 启用国语罗马字方案后，直接以纯国罗音码输入多字词组，Top 10 万词库中 93.28% 无重码词组无需任何形码即可于分隔符直接自动直出；对重码词组展示多候选，用户可手动选词或在词尾追加 1–4 位末字康熙部首形码实时过滤，筛至唯一时触发分隔符直出且退格恢复原字母。

**Independent Test**: 通过 `GwoyeuRadicalTableTest`、`RimeDictLoaderTest` 与 `FastCorrector` 词组用例，验证新 3 资产文件同步检测、纯国罗多字词原生直出、末字形码精准/前缀早停直出及退格无缝恢复。

### Implementation for User Story 1

- [X] T005 [US1] 修改 [babel/src/fastpath/FastCorrector.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.cpp) 实现纯国罗词组精确匹配（`ExactGwoyeuWord` 展示 `"<纯音码> <词组>"`，原生唯一词触发分隔符自动直出）与词尾 `1–4` 位正交辅音形码实时过滤（仅当 `isRadicalStartChar(typedSuffix[0])` 且 `queryExactFullPinyin(purePrefix)` 命中时按 `ExactSuffix > PrefixSuffix` 顺序输出 `"<purePrefix><fullSuffix> <词形>"`，支持唯一 `ExactSuffix` 与唯一早停 `PrefixSuffix` 触发自动直出，并保护退格还原）
- [X] T006 [P] [US1] 新建 [tests/fastpath/GwoyeuRadicalTableTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/fastpath/GwoyeuRadicalTableTest.cpp)（由 `tests/CMakeLists.txt` `GLOB_RECURSE CONFIGURE_DEPENDS` 自动注册，测试 TSV 解析、243 多音字同字异形后缀如 `唉/ai->kf` vs `唉/ay->k`、UTF-8 多字节末字提取、`*` 默认部首兜底、13 正交辅音集边界与畸形行防御），并同步更新 [tests/fastpath/RimeDictLoaderTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/fastpath/RimeDictLoaderTest.cpp) 校验新 3 文件清单与版本同步检测

**Checkpoint**: User Story 1（MVP）可独立编译并验证纯国罗词组连写直出、末字形码筛选与新资产同步。

---

## Phase 3: User Story 2 - 国罗单字按需形码辅助筛选与唯一自动直出 (Priority: P1)

**Goal**: 输入纯国罗单字音码时按词频展示同音单字及各自完整可续补后缀提示（`<音码><全后缀> <单字>`，200 个原生唯一字仅展示 `<音码> <单字>` 并可直接直出）；对重码单字键入 1–3 位形码后缀时精确命中优先生效、仅剩 1 条前缀命中时早停直出（例如 `aik ` → `哎`、`ayc ` → `艾`、`aycl ` → `爱`），同时禁止在多字词组内部音节间插拔形码。

**Independent Test**: 运行 `FastCorrectorTest` 验证单字纯音码同音列表提示、逐步输入 1–3 位形码收窄、短全后缀精确直出与早停直出、词中禁插码及退格还原原字母。

### Implementation for User Story 2

- [X] T007 [US2] 完善 [babel/src/fastpath/FastCorrector.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.cpp) 中纯国罗单字匹配与形码前缀过滤边界处理：精确单字命中借助 `m_gwoyeuRadicals.lookupSuffix(surfaceForm, lowerToken)` 在有非空后缀时展示 `"<pureCode><fullSuffix> <单字>"`，确认多音同音组下 `exactSuffixSurfaces.size() == 1u`（如 `aik`/`ayc`）与 `exactSuffixSurfaces.empty() && prefixSuffixSurfaces.size() == 1u`（如 `aycl`）均能精确唯一判定并隔离多词内部非末字插码
- [X] T008 [P] [US2] 扩展 [tests/fastpath/FastCorrectorTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/fastpath/FastCorrectorTest.cpp) 新增国罗音形分离单字与词组按需形码测试（覆盖重码单字展示全形码提示、原生唯一单字免形码直出、追加 1–3 位形码实时过滤、短全后缀直出 `aik`/`ayc` 与早停直出 `aycl`、重码多字词末字形码消歧、词中插码不命中以及退格删掉分隔符或形码平滑恢复）

**Checkpoint**: User Story 1 与 User Story 2 全部完成，单字与词组按需形码辅助工作流闭环可测。

---

## Phase 4: User Story 3 - 未登录多字免空格切分、高频英文保护与跨方案协同 (Priority: P2)

**Goal**: 衔接纯国罗 `8105` + Top 10 万静表的未登录多字连写 DP 切分（仅返回 Top 1–3 手动选词、绝不自动直出，流式输入不因词尾形码瞬态命中而死锁后续音节），守住 ~152 个高频单字及词组碰撞英文第 1 优先级与零误直出底线，并按 `Q2 = A` 在双开全拼时保守阻断全阴平异字自动直出。

**Independent Test**: 运行 `FastCorrectorTest`（纯国罗 DP 仅手选禁直出、流式形码转连写、英文优先如 `for`/`men`/`she`、双开全拼 `jintian ` 阻断 vs 仅开国罗 `jintian ` 直出）与 `FastCorrectorRealDictionaryPerformanceTest`（真实 10 万词库原生直出率 `>= 93%`、加权码长 `< 9.0`、末字形码唯一率 `>= 97.5%`、构网 `< 2 ms` / DP `< 8 ms`）。

### Implementation for User Story 3

- [X] T009 [US3] 修改 [babel/src/fastpath/FastCorrector.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.cpp) 对齐纯国罗 DP 与跨方案安全策略：仅当纯国罗精确匹配与词尾形码过滤均为空时触发 `UnspacedDpSegmenter::segment(m_gwoyeuTrie, ...)` 写入 `DpGwoyeuSegment`，将其候选 `surfaceForm` 纳入 `allChineseExactSurfaces` 但**绝不置 `hasAuxExactHit = true`**（遵守 `020 FR-005` 纯国罗 DP 永不直出）；确保纯音码 `queryPrefixSplit` 不展开形码后缀并维持 `Q2 = A` 保守跨方案阻断与 `ExactEnglish` 第一顺位
- [X] T010 [P] [US3] 按 `research.md §5` 审计范围更新 [tests/fastpath/FastCorrectorTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/fastpath/FastCorrectorTest.cpp)（更新 `019` 国罗 DP 自动直出断言为验证纯国罗 DP 仅手选禁直出，增补纯国罗音节重合英文如 `for`/`men`/`she` 零误转与双开全拼全阴平 `jintian ` 保守阻断 vs 单开国罗 `jintian ` 直出用例）并全面扩展 [tests/fastpath/FastCorrectorRealDictionaryPerformanceTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/fastpath/FastCorrectorRealDictionaryPerformanceTest.cpp)（校验 `schemes/` 新 3 文件、Top 10 万纯国罗条目数、词频加权平均码长 `< 9.0`、原生零重码率 `>= 93%`、按需末字形码消歧率 `>= 97.5%`、形码过滤延迟 `< 2 ms` 及未登录纯国罗长串 DP `< 8 ms`）

**Checkpoint**: 全部 3 个用户故事完整闭环，`SC-001`–`SC-005` 量化指标全部达标。

---

## Phase 5: Polish & Cross-Cutting Verification

**Purpose**: 重新配置并编译验证、全量 CTest 与专项 `-V` 回归确认、不变边界审计与清单收口。

- [X] T011 清理可能阻断签名的 `build/macos/babel/Debug/Babel.app/Contents/MacOS/latest.log`，运行 `cmake build/macos && cmake --build build/macos --parallel 8` 自动发现新增源码与测试，执行全量 `ctest --test-dir build/macos -C Debug --output-on-failure`（100% PASS）与专项 `ctest --test-dir build/macos -C Debug -R 'GwoyeuRadicalTableTest|RimeDictLoaderTest|FastCorrectorTest|FastCorrectorRealDictionaryPerformanceTest|SessionControllerTest|IpcProtocolTest' -V`
- [X] T012 按 [specs/020-gwoyeu-auxiliary-radical/quickstart.md](file:///Users/Larry/Projects/pnnh/babel/specs/020-gwoyeu-auxiliary-radical/quickstart.md) 逐项核查 `SC-001`–`SC-005` 与不变边界（确认 `git diff --stat dicts/gwoyeu_8105.dict.yaml dicts/gwoyeu_base.dict.yaml dicts/gwoyeu_ext.dict.yaml babel/content/dictionaries/8105.dict.yaml babel/content/dictionaries/base.dict.yaml babel/content/dictionaries/ext.dict.yaml babel/content/dictionaries/schemes/xiaohe_shapes.tsv babel/src/slowpath/ babel/src/ipc/` 均为空），并将 [specs/020-gwoyeu-auxiliary-radical/tasks.md](file:///Users/Larry/Projects/pnnh/babel/specs/020-gwoyeu-auxiliary-radical/tasks.md) 全部任务标为 `[X]`

---

## Dependencies & Execution Order

### Phase Dependencies

- **Foundational (Phase 1)**: 无前置阻塞；`T001`–`T004` 在各自独立文件（导出脚本+词库 / 路径与配置 / `GwoyeuRadicalTable` / 头文件注入通道）上可高度并行推进，其中 `T004` 编译依赖 `T003` 提供的 `GwoyeuRadicalTable.h` 声明
- **User Story 1 (Phase 2 - P1 🎯 MVP)**: 依赖 Phase 1（`T001`–`T004`）；`T006`（`GwoyeuRadicalTableTest` + `RimeDictLoaderTest`）仅依赖 `T002`/`T003`，可与 `T005`（`FastCorrector.cpp`）并行编写
- **User Story 2 (Phase 3 - P1)**: 顺序叠加在 [babel/src/fastpath/FastCorrector.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.cpp) 上（`T007` 依赖 `T005`），`T008` 可与 `T007` 并行
- **User Story 3 (Phase 4 - P2)**: 依赖 `T007` 完备单字与词组形码过滤边界后，由 `T009` 校准纯国罗 DP 禁直出与双开 `Q2=A`；`T010` 测试更新可与 `T009` 并行编写
- **Polish (Phase 5)**: 依赖 `T001`–`T010` 全部完成后统一运行 `cmake build/macos`、全量 CTest 与边界核查

### User Story Dependencies

- **User Story 1 (P1)**: 独立于 US2 / US3，构成首个可编译可测增量（MVP：纯国罗 Top 10 万词组 + 末字形码消歧）
- **User Story 2 (P1)**: 基于同一套词尾形码过滤引擎完善单字全形码提示与早停/精确截断判定
- **User Story 3 (P2)**: 收敛未登录纯国罗 DP 与英文/全拼双开边界

### Parallel Opportunities

- **Phase 1 并行**：`T001`（词库导出与旧资产替换）、`T002`（版本/CMake/main/QML）、`T003`（`GwoyeuRadicalTable.{h,cpp}`）可同时开展；`T003` 头文件定稿后立即可并行推进 `T004`
- **同故事内并行**：`T005` 与 `T006`（US1）、`T007` 与 `T008`（US2）、`T009` 与 `T010`（US3）均作用于互不重叠的 `src/` 与 `tests/` 文件，可并行推进

---

## Parallel Example: Foundational & Each Story

```text
# Phase 1 并行推进基础构件：
T001: dicts/scripts/export_bundled_dicts.py + babel/content/dictionaries/schemes/*
T002: DictionaryPaths + RimeDictLoader + CMakeLists.txt + main.cpp + NOTICE + SettingsPanel.qml
T003: babel/src/fastpath/GwoyeuRadicalTable.h/.cpp
T004: FastCorrector.h + SessionController.h/.cpp (T003 头文件就位后并行)

# User Story 1 (MVP) 源码与测试并行：
T005: babel/src/fastpath/FastCorrector.cpp          (纯国罗词组 + 词尾形码过滤)
T006: tests/fastpath/GwoyeuRadicalTableTest.cpp + RimeDictLoaderTest.cpp

# User Story 2 源码与测试并行：
T007: babel/src/fastpath/FastCorrector.cpp          (单字全后缀提示与精确/早停唯一直出)
T008: tests/fastpath/FastCorrectorTest.cpp          (单字/词组形码过滤与退格还原)

# User Story 3 跨方案协同与真实 10 万词库验证并行：
T009: babel/src/fastpath/FastCorrector.cpp          (纯国罗 DP 禁直出 + Q2=A 保守阻断)
T010: tests/fastpath/FastCorrectorTest.cpp + FastCorrectorRealDictionaryPerformanceTest.cpp
```

---

## Implementation Strategy

### MVP First (Phase 1 + User Story 1)

1. 完成 **Phase 1 (Foundational)**：`T001`–`T004` 导出新版 Top 10 万纯国罗随包资产并接通 `GwoyeuRadicalTable`
2. 完成 **Phase 2 (User Story 1)**：`T005`–`T006` 率先验证纯国罗 Top 10 万多字词直接直出与末字形码筛选能力
3. **验证检查点**：编译通过并跑通 `GwoyeuRadicalTableTest` 与 `RimeDictLoaderTest`

### Incremental Delivery

1. 交付 **Phase 3 (User Story 2)**：`T007`–`T008` 补充单字按需形码筛选、早停直出与词中禁插码保护
2. 交付 **Phase 4 (User Story 3)**：`T009`–`T010` 完成纯国罗 DP 仅手选、英文保护、双开 `Q2=A` 阻断及真实 10 万词库性能回归
3. 完成 **Phase 5 (Polish)**：`T011`–`T012` 运行全量 130+ CTest 回归与边界 `git diff` 核查收口
