# 任务清单：随包白霜词库精简 Top 10 万与小鹤音形 / 国罗+部首多方案混输支持

**输入**：来自 `/specs/018-multi-scheme-compact-dict/` 的设计文档  
**前置条件**：[plan.md](file:///Users/Larry/Projects/pnnh/babel/specs/018-multi-scheme-compact-dict/plan.md)（必需）、[spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/018-multi-scheme-compact-dict/spec.md)（必需）、[research.md](file:///Users/Larry/Projects/pnnh/babel/specs/018-multi-scheme-compact-dict/research.md)、[data-model.md](file:///Users/Larry/Projects/pnnh/babel/specs/018-multi-scheme-compact-dict/data-model.md)、[multi-scheme-input-contract.md](file:///Users/Larry/Projects/pnnh/babel/specs/018-multi-scheme-compact-dict/contracts/multi-scheme-input-contract.md)、[quickstart.md](file:///Users/Larry/Projects/pnnh/babel/specs/018-multi-scheme-compact-dict/quickstart.md)

**语言约束**：除文件路径、技术标识符与命令外，任务描述均使用简体中文。  
**格式说明**：`[P]` 表示可与同阶段无依赖任务并行执行（涉及不同文件）；`[US#]` 表示任务所属的用户故事；每条任务均包含精确的文件路径。

---

## Phase 1: Setup（离线裁剪脚本与版本/路径约定）

**目的**：提供随包精简词库与辅助方案资源的离线导出工具，并在 `DictionaryPaths` 中集中定义新版哨兵及 `schemes/` 路径约定。

- [X] T001 编写 `dicts/scripts/export_bundled_dicts.py`：从全量白霜（`8105` + `base` + `ext`）按统一 7 亿语料权重排序去重并截断输出 Top 100,000 词至 `babel/content/dictionaries/{base,ext}.dict.yaml`（同步校准 `8105.dict.yaml`），并从 `dicts/xiaohe/data/xiaohe_shapes.tsv` 与 `dicts/gwoyeu_radicals/` 导出 `8105` 单字表及白霜统一权重 Top 30,000 词表至 `babel/content/dictionaries/schemes/{xiaohe_shapes.tsv,gwoyeu_radicals_8105.dict.yaml,gwoyeu_radicals_top30k.dict.yaml}`
- [X] T002 [P] 扩展 `babel/src/fastpath/DictionaryPaths.h` 与 `babel/src/fastpath/DictionaryPaths.cpp`：将 `kBundledDictionaryVersion` 升级为 `"rime-frost-1.0.6-compact-100k"`，并新增 `conventionalSchemesDirectory()`、`conventionalXiaoheShapesFilePath()`、`conventionalGwoyeu8105FilePath()` 与 `conventionalGwoyeuWordsFilePath()`

---

## Phase 2: Foundational（音节边界存储、小鹤编码器与格位数据结构）

**目的**：扩展音节边界持久化、构建纯 C++ 小鹤四码动态派生器并扩展候选来源与自动直出格位字段，作为所有用户故事的共同前置基础。

**⚠️ 关键前置**：Phase 3–6 均依赖本阶段完成。

- [X] T003 扩展 `babel/src/fastpath/DictionarySchema.h`、`babel/src/fastpath/DictionarySchema.cpp` 与 `babel/src/fastpath/RimeDictLoader.cpp`：在 `DictionaryEntry` 末尾追加默认空串字段 `pinyinSyllables`，在 `dictionary_entry` SQLite 表新增 `pinyin_syllables TEXT NOT NULL DEFAULT ''` 列（含旧表 `ALTER TABLE` 迁移守卫），并在 `parseDictionaryFileContent()` 解析写入原始空格分隔音节串
- [X] T004 [P] 新增 `babel/src/fastpath/XiaoheEncoder.h` 与 `babel/src/fastpath/XiaoheEncoder.cpp`（`babel/src/CMakeLists.txt` 通过 `GLOB_RECURSE` 自动收录）：实现 `loadShapesFromTsv()`、小鹤双拼音节映射、单字/2 字/3 字/4+ 字四码定长派生规则，以及从 `DictionaryEntry` 列表提取全部单字与按权重降序前 30,000 条多字词生成四码条目的 `buildXiaoheEntries()`
- [X] T005 [P] 扩展 `babel/src/fastpath/PinyinLattice.h` 与 `babel/src/fastpath/PinyinLattice.cpp`：在 `CandidateEntry::Source` 新增国罗+部首与小鹤音形的精确/前缀来源枚举值，并在 `PinyinLatticeCell` 新增 `autoResolvedSurface` 字段与按 `manualOverride > autoResolvedSurface > originalToken` 解析的 `effectiveSurface()` 渲染方法（同步适配 `PinyinLattice::toDisplayText()`）

**检查点**：基础设施编排就绪，可推进精简词库迁移（US1）、多方案接入（US2）、设置与排序（US3）及零歧义自动直出（US4）。

---

## Phase 3: User Story 1 - 随包白霜词库精简至 Top 10 万词并无损升级重建 (Priority: P1 🎯 MVP)

**目标**：落地随包 ~10.85 万条精简词库、`schemes/` 隔离打包与旧库重建机制，验证冷启动规模降幅 >80%、单次查询 `< 5 ms` 且个人选词记忆与自定义词库 100% 保留。

**独立测试标准**：运行导出脚本并完成同步升级逻辑后，执行 `RimeDictLoaderTest` 与 `FastCorrectorRealDictionaryPerformanceTest` 即可独立验证随包词库规模、升级清库重建、保留 `user_lexicon.sqlite3` / `pinyin_syllables` 存取及实时查询延迟达标（`SC-001`、`SC-003`）。

- [X] T006 [US1] 执行 `python3 dicts/scripts/export_bundled_dicts.py` 生成精简版 `babel/content/dictionaries/{8105,base,ext}.dict.yaml` 与 `babel/content/dictionaries/schemes/` 资产，更新 `babel/content/dictionaries/NOTICE-rime-frost.txt` 注明 Top 10 万词频裁剪处理与鹤形/国罗数据来源许可，并同步更新 `babel/CMakeLists.txt` 的 `DICTIONARY_SOURCES` 以内嵌 `content/dictionaries/schemes/*`
- [X] T007 [US1] 更新 `babel/src/fastpath/RimeDictLoader.cpp` 的 `needsBundledDictionarySync()`（扩及校验 `schemes/` 3 文件完整存在）与 `babel/main.cpp` 的 `deployBundledDictionariesIfNeeded()`（覆盖拷贝根目录 5 文件与 `schemes/` 3 文件、清理旧 `dictionary.sqlite3*` 后写入新哨兵 `"rime-frost-1.0.6-compact-100k"`，绝不触碰 `user_lexicon.sqlite3` / 英文词表 / 自定义 `.dict.yaml`）
- [X] T008 [US1] 扩展 `tests/fastpath/RimeDictLoaderTest.cpp`（校验 `pinyinSyllables` 存取、新版含 `schemes/` 哨兵检测与升级清库无损保留）与 `tests/fastpath/FastCorrectorRealDictionaryPerformanceTest.cpp`（更新规模断言至 `105,000–112,000` 条，并收紧预热后 `buildLattice()` 单次延迟上限 `< 5 ms`）

**检查点**：MVP 精简版随包词库资产、新版升级部署与真实性能测试已独立通过。

---

## Phase 4: User Story 2 - 小鹤音形与国语罗马字+部首双方案接入 (Priority: P1)

**目标**：让 `FastCorrector` 在开启对应方案时能够按需从 `XiaoheEncoder` 与 `schemes/gwoyeu_radicals_*.dict.yaml` 构建检索索引，实现小鹤 Top 3 万与国罗+部首 Top 3 万编码精确与前缀查表。

**独立测试标准**：在 `XiaoheEncoderTest` 与 `FastCorrectorTest` 中分别检验小鹤规则（单字及前 3 万词截断边界）与国罗+部首 `8105`/Top 3 万加载查询，确认关闭辅助方案时不产生任何辅助 Trie 内存或候选污染（`SC-002`、`SC-003`）。

- [X] T009 [US2] 在 `babel/src/fastpath/RimeDictLoader.h` 与 `babel/src/fastpath/RimeDictLoader.cpp` 新增单文件读取解析方法 `loadEntriesFromFile()`，并扩展 `babel/src/fastpath/FastCorrector.h` 与 `babel/src/fastpath/FastCorrector.cpp` 构造函数/选项（新增 `enablePinyin` / `enableXiaohe` / `enableGwoyeuRadicals`），按需构建 `m_trie`、`m_xiaoheTrie`（`8105` + 权重 Top 3 万）与 `m_gwoyeuTrie`（支持国罗空格与连写）
- [X] T010 [P] [US2] 新增 `tests/fastpath/XiaoheEncoderTest.cpp`（通过 `tests/CMakeLists.txt` 的 `GLOB_RECURSE CONFIGURE_DEPENDS` 自动发现注册）：验证小鹤双拼全部音节映射、单字 `8105` 鹤形加载、2/3/4+ 字词组四码转换，以及超过 `30,000` 条时按权重截断低频长尾词

**检查点**：三套输入方案均可在 `FastCorrector` 层独立或组合查表。

---

## Phase 5: User Story 3 - 设置页多方案独立开关与统一候选优先级排序 (Priority: P1)

**目标**：固化 `精确英文 > 精确国罗+部首 > 精确全拼 > 精确小鹤` 候选排序与去重规则，并在设置页面提供独立持久化的方案开关与“全关闭兜底”防护。

**独立测试标准**：通过 `FastCorrectorTest` 验证多方案同时开启时精确英文（如 `code`/`for`/`get`）、国罗与全拼/小鹤同码异字（如 `zhao`/`yule`）严格遵守固定排序与去重；通过 `SessionControllerTest` 验证默认开关态、`QSettings` 持久化及防全关闭兜底（`SC-004`）。

- [X] T011 [US3] 在 `babel/src/fastpath/FastCorrector.cpp` 的 `buildLatticeCell()` 实现已开启方案过滤检索、按 `ExactEnglish > ExactGwoyeuChar/Word > ExactPinyinChar/Word > ExactXiaoheChar/Word` 严格固定精确层优先级与同 `surfaceForm` 去重，以及前缀层各方案桶整合排序
- [X] T012 [P] [US3] 在 `babel/src/session/SessionController.h` 与 `babel/src/session/SessionController.cpp` 新增 `pinyinSchemeEnabled`、`xiaoheSchemeEnabled`、`gwoyeuSchemeEnabled`、`autoResolveUnambiguousEnabled` 四个 `Q_PROPERTY`、接入 `QSettings`（含首次开启小鹤/国罗联动默认打开自动转写与至少保留 1 个方案开启兜底），并在开关变更时复用内存词库及 `schemes/` 资产实时重建轻量 `FastCorrector` 实例刷新草稿候选
- [X] T013 [P] [US3] 更新 `babel/content/SettingsPanel.qml`：新增“中文输入方案”独立开关组（全拼默认开、小鹤音形、国语罗马字+康熙部首）与“无歧义编码自动转写”开关项，并同步底部版权致谢文案补齐白霜 `1.0.6` 裁剪说明与小鹤/国罗辅助数据来源声明

**检查点**：用户可通过设置面板随时启停方案、偏好重启保留且多方案同框优先级严格一致。

---

## Phase 6: User Story 4 - 非英文零歧义唯一命中的快流自动直出 (Priority: P2)

**目标**：在用户输入分隔符（空格或词边界标点）结束词元时，对满足“非高频英文词表 + 已启用方案间无跨方案异字冲突 + 国罗/小鹤零歧义唯一命中 1 个汉字/词条”的编码自动直出汉字（输入中保留原文、回删还原），并将结果无缝送入上下文与慢流转写链路。

**独立测试标准**：通过 `FastCorrectorTest` 与 `SessionControllerTest` 检验 `jey `（直出“这”）、`jey` 尚未敲空格（仍显示 `jey`）、回删空格退回 `jey`（恢复 `jey`）、`code `/`for `（保留英文原词）、`zhao `（跨方案多义不直出），以及直出汉字进入上下文重排窗口与调试预览文本（`SC-004`、`SC-005`）。

- [X] T014 [US4] 在 `babel/src/fastpath/FastCorrector.cpp` 的 `buildLattice()` 实现分隔符结束封闭词元判定与四重安全护栏（开启 `autoResolveUnambiguous`、非英文词表词、命中精确国罗/小鹤、全部已开启中文方案精确命中去重后唯一 `surfaceForm`）以填充 `cell.autoResolvedSurface`；同步将 `babel/src/session/SessionController.cpp` 中的 `rebuildDebugPreviewText()` 与 `buildContextWindow()` 统一改为读取 `cell.effectiveSurface()`
- [X] T015 [US4] 扩展 `tests/fastpath/FastCorrectorTest.cpp`（覆盖多方案固定排序、`zhao`/`yule` 全拼在先、同表面去重、`code`/`for`/`get` 英文不直出、分隔符前保留/分隔符后直出/回删还原、多候选不直出与全拼单选不直出）与 `tests/session/SessionControllerTest.cpp`（覆盖方案开关默认值、`QSettings` 持久化、首次联动默认自动转写、全关闭兜底及工作台实时预览流转）

**检查点**：全部 4 个用户故事均已实现并具备独立单元测试支撑。

---

## Phase 7: Polish & Cross-Cutting Concerns（本机清库、全量构建测试与规范复核）

**目的**：清理本地开发环境旧索引以同步应用新版精简词库与 `schemes/` 资产，完成全量 CMake 构建与 100% CTest 通过，并逐项复核 `SC-001`–`SC-005` 与不变边界。

- [X] T016 清理本机 `$HOME/Library/Application Support/Babel/dictionary.sqlite3*` 与 `.bundled-dict-version`（严格保留 `user_lexicon.sqlite3`），移除过期 `build/macos/babel/Debug/Babel.app/Contents/MacOS/latest.log`，重新执行 `cmake build/macos && cmake --build build/macos --parallel 8 && ctest --test-dir build/macos -C Debug --output-on-failure`（含发现并运行新增 `XiaoheEncoderTest`）确认 100% PASS
- [X] T017 对照 `specs/018-multi-scheme-compact-dict/quickstart.md` 与 `spec.md` `SC-001`–`SC-005` 逐项复核随包规模、`< 5 ms` 延迟、英文保护、零歧义分隔符直出、以及 `slowpath/` / `ipc/` / `macos/` / `UserLexiconStore` / `ContextReranker` 与 `dicts/` 全量码表（除 `export_bundled_dicts.py` 外）零改动边界，更新 `tasks.md` 状态并整理交付报告

---

## 依赖关系与执行顺序

### 阶段依赖

- **Phase 1 (Setup)**: `T001` 与 `T002` 可并行，无前置代码依赖。
- **Phase 2 (Foundational)**: `T003`、`T004`、`T005` 涉及不同源文件组，可高度并行；全部完成后解锁 Phase 3–6。
- **Phase 3 (US1 - MVP)**: 依赖 `T001`–`T003`；`T006` 产出随包资源，`T007` 接入部署与版本校验，`T008` 验证精简规模与延迟。
- **Phase 4 (US2)**: 依赖 `T002`、`T004`、`T006`；`T009`（`RimeDictLoader` + `FastCorrector`）与 `T010`（`XiaoheEncoderTest`）文件互不重叠可并行。
- **Phase 5 (US3)**: 依赖 `T005`、`T009`；`T011`（`FastCorrector` 排序去重）、`T012`（`SessionController` 属性持久化）与 `T013`（`SettingsPanel.qml` UI）涉及不同层，可并行开发。
- **Phase 6 (US4)**: 依赖 `T005`、`T011`、`T012`；`T014` 实现直出判定与上下文透传，`T015` 补充端到端与边界单测。
- **Phase 7 (Polish)**: 依赖 `T001`–`T015` 全部完成。

### 并行机会举例

```text
# Phase 2 基础设施全并行：
Task: T003 (DictionarySchema.* + RimeDictLoader::parseDictionaryFileContent)
Task: T004 (XiaoheEncoder.h/.cpp)
Task: T005 (PinyinLattice.h/.cpp)

# Phase 5 跨层并行（T009 就绪后）：
Task: T011 (FastCorrector.cpp 优先级排序与同表面去重)
Task: T012 (SessionController.h/.cpp 开关属性、QSettings 与轻量重建)
Task: T013 (SettingsPanel.qml UI 开关卡片与底部声明更新)
```

---

## 实施策略（MVP 优先 + 增量验证）

1. **先交付 MVP（Phase 1 → Phase 2 → Phase 3 / US1）**：先行完成白霜 Top 10 万裁剪、版本升级无损重建与 `< 5 ms` 真实性能基线验收，确保全拼核心体验瘦身成功。
2. **增量解锁多方案查表与开关（Phase 4 → Phase 5 / US2–US3）**：接入 `XiaoheEncoder` 与 `schemes/` 国罗加载，随后上线设置页三开关与固定排序规则，保证未开新方案用户零感知零干扰。
3. **最终交付流畅混输体验（Phase 6 / US4 → Phase 7）**：加上分隔符触发且不误伤英文的零歧义直出机制，完成后执行全量本机清理、编译与 100%+ 回归验证。
