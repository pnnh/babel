# 任务清单：随包中文拼音词库升级至白霜拼音（1.0.6）

**输入**：来自 `/specs/017-rime-frost-dictionary-upgrade/` 的设计文档
**前置条件**：[plan.md](file:///Users/Larry/Projects/pnnh/babel/specs/017-rime-frost-dictionary-upgrade/plan.md)（必需）、[spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/017-rime-frost-dictionary-upgrade/spec.md)（必需）、[research.md](file:///Users/Larry/Projects/pnnh/babel/specs/017-rime-frost-dictionary-upgrade/research.md)、[data-model.md](file:///Users/Larry/Projects/pnnh/babel/specs/017-rime-frost-dictionary-upgrade/data-model.md)、[bundled-dictionary-upgrade-contract.md](file:///Users/Larry/Projects/pnnh/babel/specs/017-rime-frost-dictionary-upgrade/contracts/bundled-dictionary-upgrade-contract.md)、[quickstart.md](file:///Users/Larry/Projects/pnnh/babel/specs/017-rime-frost-dictionary-upgrade/quickstart.md)

**测试说明**：本清单包含版本同步与升级清库隔离单元测试以及全量白霜 `1.0.6` 真实规模性能与词频校验测试，确保老环境旧索引彻底重建而个人选词记忆 100% 保留。

**语言约束**：除文件相对路径、技术标识符与命令外，任务描述均使用简体中文。

**格式说明**：`[P]` 表示可与同阶段无依赖任务并行执行（涉及不同文件）；`[US#]` 表示任务所属的用户故事；每条任务均包含精确的文件路径。

## Phase 1: Setup（路径约定与版本哨兵常量）

**目的**：在 `DictionaryPaths` 中集中定义随包词库版本常量、词典索引库路径及版本标记文件路径。

- [X] T001 扩展 `babel/src/fastpath/DictionaryPaths.h` 与 `babel/src/fastpath/DictionaryPaths.cpp`：新增 `kBundledDictionaryVersion`（`"rime-frost-1.0.6"`）、`conventionalDictionaryDbPath()`（`<AppData>/dictionary.sqlite3`）与 `conventionalDictionaryVersionFilePath()`（`<AppData>/dictionaries/.bundled-dict-version`）

---

## Phase 2: Foundational（版本比对与旧索引清理工具）

**目的**：构建无 UI/无 Qt 资源依赖的纯 C++ 版本比对与 SQLite 旧索引清理工具函数，供 `main.cpp` 与 GoogleTest 单元测试共用。

**⚠️ 关键前置**：Phase 4–5 依赖本阶段完成。

- [X] T002 扩展 `babel/src/fastpath/RimeDictLoader.h` 与 `babel/src/fastpath/RimeDictLoader.cpp`：新增 `needsBundledDictionarySync()`、`writeBundledDictionaryVersion()` 与 `resetDictionaryIndexDatabase()`（清理 `dictionary.sqlite3` 及其 `-wal`/`-shm` 伴生文件，绝不触碰个人记忆库或用户自定义词库）

**检查点**：`DictionaryPaths` 与 `RimeDictLoader` 编译就绪后，即可推进白霜资产替换（US1）、版本同步链路（US2）与 GPLv3 合规声明更新（US3）。

---

## Phase 3: User Story 1 - 随包核心简体单字与词库整体切换为白霜拼音 (Priority: P1 🎯 MVP)

**目标**：将 `8105`、`base`、`ext` 整体替换为白霜拼音 `1.0.6` 原生三表并验证条目精简 `>30%`、`ext` 真实词频生效及废词清除。

**独立测试标准**：完成文件替换并运行 `FastCorrectorRealDictionaryPerformanceTest`，可独立于安装部署路径验证白霜规模、`ext` 权重梯度、旧废词清零、新高频词命中与真实规模延迟基线。

- [X] T003 [US1] 将 `temp/rime-frost-1.0.6/cn_dicts/8105.dict.yaml`、`base.dict.yaml`、`ext.dict.yaml` 原样替换至 `babel/content/dictionaries/` 对应三文件（保留 `common-english-words.txt` 不变，严禁引入 `41448`/`GB18030-2022`/`cn_dicts_cell`/`tencent`）
- [X] T004 [P] [US1] 扩展 `tests/fastpath/FastCorrectorRealDictionaryPerformanceTest.cpp`：验证真实随包词库加载规模精简至约 58 万–63 万条（`>30%` 减量）、`ext.dict.yaml` 权重具备真实语料梯度（非全员 `100`）、旧雾凇高权废词（`收藏本页`、`软件类别`）已清零且白霜高频词（`作出`、`耳熟能详`、`披萨`）可命中，并维持真实词库低延迟基线（`SC-001`、`SC-002`、`SC-004`）

**检查点**：MVP 白霜随包词库资产与真实规模验证测试已可独立通过。

---

## Phase 4: User Story 2 - 本地随包词库同步与旧索引干净重建（保留个人记忆）(Priority: P1)

**目标**：使应用启动部署流程支持按 `.bundled-dict-version` 识别旧环境并干净覆盖随包文件、删除重建旧 `dictionary.sqlite3`，同时完整保留 `user_lexicon.sqlite3` 与用户自定义 `.dict.yaml`。

**独立测试标准**：在 `RimeDictLoaderTest` 模拟含旧版 `dictionary.sqlite3` 废词、`NOTICE-rime-ice.txt`、个人 `user_lexicon.sqlite3` 及用户自定义 `.dict.yaml` 的目录，验证升级流程执行后旧废词 100% 清除且个人记忆与自定义词库 100% 保留。

- [X] T005 [US2] 更新 `babel/main.cpp` 中 `deployBundledDictionariesIfNeeded()`：调用 `RimeDictLoader::needsBundledDictionarySync()` 检测首次安装或随包升级，覆盖部署 5 个随包文件（`8105`/`base`/`ext` 与 `LICENSE-rime-frost.txt` / `NOTICE-rime-frost.txt`）、删除旧署名文件（`LICENSE-rime-ice.txt` / `NOTICE-rime-ice.txt`）、调用 `resetDictionaryIndexDatabase()` 清理旧索引库并仅在全部成功后写入版本哨兵
- [X] T006 [P] [US2] 更新 `babel/src/session/SessionController.cpp`：将 `loadProductionDictionaryEntries()` 内的词典索引路径统一复用 `DictionaryPaths::conventionalDictionaryDbPath()`
- [X] T007 [US2] 扩展 `tests/fastpath/RimeDictLoaderTest.cpp`：新增版本检测与落盘、模拟旧版 `rime-ice` 索引升级覆盖清理重建（旧废词 100% 清除、白霜新词与用户自放 `.dict.yaml` 及 `user_lexicon.sqlite3` 100% 无损保留）以及 `0` 权重词条安全解析单元测试（`SC-003`、`FR-002`）

**检查点**：版本检测、升级覆盖部署与无损索引重建逻辑已完全接入并验证通过。

---

## Phase 5: User Story 3 - GPLv3 开源合规声明更新与衍生码表边界隔离 (Priority: P2)

**目标**：同步切换随包许可证、来源声明、`CMakeLists.txt` Qt 资源与设置页底部致谢信息至白霜 `1.0.6`（GPL-3.0），同时严格保持 `dicts/` 衍生目录不变。

**独立测试标准**：核查随包 `LICENSE-rime-frost.txt` / `NOTICE-rime-frost.txt`、`babel/CMakeLists.txt` 与 `SettingsPanel.qml` 致谢文本准确无误且 `dicts/` 零改动。

- [X] T008 [US3] 更新随包 GPLv3 许可与声明资产及资源打包清单：拷贝 `temp/rime-frost-1.0.6/LICENSE` 至 `babel/content/dictionaries/LICENSE-rime-frost.txt`、编写 `babel/content/dictionaries/NOTICE-rime-frost.txt`（注明 `gaboolic/rime-frost` 1.0.6 GPL-3.0 与上游 `iDvel/rime-ice` 衍生来源）、删除旧 `LICENSE-rime-ice.txt` 与 `NOTICE-rime-ice.txt`，并同步更新 `babel/CMakeLists.txt` 的 `DICTIONARY_SOURCES`
- [X] T009 [P] [US3] 更新 `babel/content/SettingsPanel.qml` 底部致谢文本为“拼音词库数据来源于 gaboolic/rime-frost（1.0.6，GPLv3，衍生自 iDvel/rime-ice），详见随包 LICENSE-rime-frost.txt / NOTICE-rime-frost.txt”

**检查点**：全部 3 个用户故事的词库切换、升级重建、合规署名与自动化验证任务就绪。

---

## Phase 6: Polish & Cross-Cutting Concerns（本机旧库清理、构建校验与端到端复核）

**目的**：清理本机旧索引数据库使开发环境同步生效，完成全量 CMake/CTest 编译验收，并按 `quickstart.md` 与 `SC-001`–`SC-005` 逐项复核。

- [X] T010 清理本机开发环境旧词库索引缓存（`~/Library/Application Support/Babel/dictionary.sqlite3` 及其 `-wal`/`-shm`，严格保留 `user_lexicon.sqlite3`），并执行 `cmake build/macos && cmake --build build/macos --parallel 8 && ctest --test-dir build/macos -C Debug --output-on-failure` 验证编译零错误且 100% CTest 通过
- [X] T011 对照 `specs/017-rime-frost-dictionary-upgrade/quickstart.md` 与 `spec.md` `SC-001`–`SC-005` 逐项复核词库精简规模、废词清零、个人记忆保留、真实词库延迟基线及 `git diff dicts/` 零改动边界

---

## 依赖关系与执行顺序

### 阶段依赖

- **Phase 1 (Setup)**: 无前置依赖，`T001` 立即开始。
- **Phase 2 (Foundational)**: `T002` 依赖 `T001` 定义的常量与路径约定。
- **Phase 3 (US1 - P1 🎯 MVP)**: `T003` 可在 Phase 1 起随时开展；`T004` 依赖 `T003` 完成文件替换后校验真实数据。
- **Phase 4 (US2 - P1)**: 依赖 `T001` 与 `T002`；`T005`（`main.cpp`）、`T006`（`SessionController.cpp`）与 `T007`（`RimeDictLoaderTest.cpp`）文件互不重叠，可并行执行（最终集成运行前须确保 `T008` 资源文件已就位以便 `main.cpp` Qt 资源拷贝成功）。
- **Phase 5 (US3 - P2)**: `T008` 与 `T009` 文件互不重叠，可并行执行；`T008` 完成后立即满足 `T005` 运行期与 `babel/CMakeLists.txt` 构建所需新许可/声明文件名。
- **Phase 6 (Polish)**: 依赖所有开发、资产与测试任务（`T001`–`T009`）完成。

### 并行机会举例

```text
# Phase 3 & Phase 5 资源与测试并行：
Task: T004 (FastCorrectorRealDictionaryPerformanceTest.cpp)  # 在 T003 落盘后
Task: T009 (SettingsPanel.qml 致谢更新)

# Phase 4 并行（T001、T002 就绪后）：
Task: T005 (main.cpp 部署与删旧索引调用)
Task: T006 (SessionController.cpp 路径复用)
Task: T007 (RimeDictLoaderTest.cpp 版本同步与升级隔离用例)
```

---

## 实施策略

### MVP 优先（Phase 1 + Phase 2 + Phase 3）

1. 完成 **Phase 1 (`T001`)** 与 **Phase 2 (`T002`)**，落地版本常量与同步清理基础函数；
2. 完成 **Phase 3 (`T003`–`T004`)**，落地白霜 `1.0.6` 三核心词库文件并跑通 `FastCorrectorRealDictionaryPerformanceTest`；
3. 随后增量完成 **Phase 4 (`T005`–`T007`)** 打通旧环境无损删库重建，完成 **Phase 5 (`T008`–`T009`)** 更新 GPLv3 合规声明与设置文案，最后执行 **Phase 6 (`T010`–`T011`)** 清理本机旧库、全量构建测试并核查 `dicts/` 零改动。

### 说明

- 更改 `babel/CMakeLists.txt` 与替换 `babel/content/dictionaries/` 后，需重新运行 `cmake build/macos` 以刷新 Qt `ASSETS_SOURCES` 内嵌资源清单；
- 本文档仅规划开发与验证任务，不含源码修改；执行阶段请通过 `/speckit-implement` 逐步推进并勾选 `[x]`。
