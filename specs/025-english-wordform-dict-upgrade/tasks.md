# Tasks: 英文表层词形词表扩容与真实词频权重支持（方案 A+C）

**Input**: Design documents from `/specs/025-english-wordform-dict-upgrade/`

**Prerequisites**: [plan.md](file:///Users/Larry/Projects/pnnh/babel/specs/025-english-wordform-dict-upgrade/plan.md)（必需）、[spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/025-english-wordform-dict-upgrade/spec.md)（必需）、[research.md](file:///Users/Larry/Projects/pnnh/babel/specs/025-english-wordform-dict-upgrade/research.md)、[data-model.md](file:///Users/Larry/Projects/pnnh/babel/specs/025-english-wordform-dict-upgrade/data-model.md)、[quickstart.md](file:///Users/Larry/Projects/pnnh/babel/specs/025-english-wordform-dict-upgrade/quickstart.md)

**语言（宪章《语言与文档规范》）**：任务描述 MUST 使用简体中文；文件路径、符号名、命令可保留英文。

**Format**: `- [ ] [TaskID] [P?] [Story?] Description with file path`
- **[P]**: 可并行执行（涉及不同文件且无未完成前置依赖）
- **[US1]/[US2]/[US3]**: 对应 [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/025-english-wordform-dict-upgrade/spec.md) 中的用户故事

---

## Phase 1: Setup（环境与基线核对）

**Purpose**: 核对离线词表生成环境（`uv`）及待修改源码基线。

- [x] T001 检查 `uv --version` 可用性以及 `dicts/COCA60000.txt`、`babel/src/fastpath/EnglishWordList.h/.cpp`、`babel/src/fastpath/DictionaryPaths.h`、`babel/main.cpp`、`babel/CMakeLists.txt` 基线

---

## Phase 2: User Story 2 / Foundational — `EnglishWordList` 两列真实词频权重解析与向后兼容 (Priority: P1)

**Purpose**: 率先打通 `word<TAB>weight` 解析、注释跳过、异常权重容错与按真实权重稳定排序建 Trie，同时保持 100% 单列向后兼容（为新版 `common-english-words.txt` 加载奠定基础）。

**Independent Test**: 运行 `EnglishWordListTest` 验证：乱序输入两列权重文件后按降序建表并在 `queryByPrefix()` 返回正确顺序、`#` 注释与空行跳过、非法权重安全降级、既有纯单列词表与 `fromWords()` 用例全数通过。

- [x] T002 [US2] 在 `babel/src/fastpath/EnglishWordList.h` 中更新类文档注释（说明支持 `word<TAB>weight` 与单列向后兼容），并声明内部 `WordEntry` 结构及共享建表方法 `buildIndexFromEntries`
- [x] T003 [US2] 在 `babel/src/fastpath/EnglishWordList.cpp` 中实现 `loadFromFile()` 升级：忽略空行与 `#` 注释行，解析可选第二列正浮点权重（非法/非正数字容错回退），同名单词取较大权重去重，按权重降序稳定排序后统一由 `buildIndexFromEntries` 构建哈希与 ASCII Trie；`buildIndexFromUniqueWords` 复用同一条构建逻辑
- [x] T004 [US2] 在 `tests/fastpath/EnglishWordListTest.cpp` 中补充 US2 单元测试：覆盖乱序 `word<TAB>weight` 解析与 `queryByPrefix()` 排序、`#` 注释与空行跳过、同名冲突取较高权重、以及非法/负数/NaN 权重行安全容错

**Checkpoint**: `EnglishWordList` 具备完整两列权重支持与单列向后兼容性，可执行 `EnglishWordListTest` 验证。

---

## Phase 3: User Story 1 — 10–12 万真实表层词形词表构建与高覆盖验证 (Priority: P1) 🎯 MVP

**Goal**: 通过可复现离线构建脚本产出现代真实语料表层词形（Wordforms）+ IT/职场词汇增补 + COCA 兜底并集，完整覆盖不规则变形、规则变形及常用科技缩写，替代旧版 5.4 万纯 Lemma 词表。

**Independent Test**: 运行离线脚本生成 `common-english-words.txt`，并通过 `EnglishWordListTest` 与 `FastCorrectorTest` 验证词条总数在 `100,000–120,000` 区间、全部为干净 `[a-z]+` 词形，且抽检的 `is/are/was/were/went/bought/children/systems/developers/implementing/api/sdk/cli/ui/ux/ip/ai/llm/docker/github` 100% 精确命中及前缀补全正常。

- [x] T005 [P] [US1] 新增离线词表构建脚本 `dicts/scripts/build_english_wordforms.py`：整合 `wordfreq` 英文表层词形（按 $\max(1, \text{round}(10^{\text{zipf} - 2.0}))$ 映射权重、清洗仅保留 `[a-z]+` 且单字母仅留 `a`/`i`）、精选现代 IT/职场高频词与缩写白名单、以及 `dicts/COCA60000.txt` 尾部兜底并集，截断至 `100,000–120,000` 条并按权重降序输出 `word<TAB>weight`；退出前内置核心变形与缩写覆盖断言
- [x] T006 [US1] 使用 `uv run --with wordfreq python3 dicts/scripts/build_english_wordforms.py` 生成更新 `babel/content/dictionaries/common-english-words.txt`（< 2.2 MB）并创建对应开源数据许可声明 `babel/content/dictionaries/NOTICE-english-wordfreq.txt`
- [x] T007 [US1] 在 `tests/fastpath/EnglishWordListTest.cpp` 中补充真实随包英文词表集成回归测试：校验实际加载 `common-english-words.txt` 的去重条目数位于 `[100000, 120000]`、抽检全套不规则变形、规则变形及现代 IT 高频词全部命中且前缀补全 `bough`→`bought`、`implementi`→`implementing` 正常排序输出

**Checkpoint**: 核心「方案 A + C」词表与加载权重闭环完整交付，MVP 可独立编译测试验证。

---

## Phase 4: User Story 3 — 随包英文词表热更新部署与版本哨兵同步 (Priority: P2)

**Goal**: 将 `common-english-words.txt` 与 `NOTICE-english-wordfreq.txt` 纳入随包版本哨兵同步流程，保证旧版本存量用户升级应用后自动无感更新为新版 10–12 万英文词表。

**Independent Test**: 编译打包检查随包 Qt 资源包含新版词表与声明文件，升级 `DictionaryPaths::kBundledDictionaryVersion` 后验证 `deployBundledDictionariesIfNeeded()` 自动覆盖同步且不触碰用户个人词库。

- [x] T008 [P] [US3] 在 `babel/CMakeLists.txt` 的 `DICTIONARY_SOURCES` 资源列表中增补 `content/dictionaries/NOTICE-english-wordfreq.txt`（确认 `content/dictionaries/common-english-words.txt` 已在其中）
- [x] T009 [P] [US3] 在 `babel/src/fastpath/DictionaryPaths.h` 中将 `kBundledDictionaryVersion` 升级为 `"rime-frost-1.0.6-gwoyeu-aux-100k-en-120k"`
- [x] T010 [US3] 更新 `babel/main.cpp`：将 `"common-english-words.txt"` 与 `"NOTICE-english-wordfreq.txt"` 并入 `deployBundledDictionariesIfNeeded()` 的 `kBundledFiles[]`（将第 104 行硬编码文件数替换为 `std::size(kBundledFiles)`），并将 `deployBundledCommonEnglishWordsIfNeeded()` 收敛为仅当版本哨兵同步后文件仍缺失时的防御兜底

**Checkpoint**: 升级版本哨兵同步闭环就绪，新老用户升级均可自动获得新版词表。

---

## Phase 5: Polish & Verification（全量构建、性能与文档验证）

**Purpose**: 验证全量编译、140+ CTest（含千万词/10 万词性能测试）及文档说明一致性。

- [x] T011 运行 `cmake --build build/macos --config Debug -j` 与 `ctest --test-dir build/macos -C Debug --output-on-failure` 验证全量目标编译成功与 100% 单元测试（含 `FastCorrectorRealDictionaryPerformanceTest`）通过
- [x] T012 [P] 最小化更新根目录 [README.md](file:///Users/Larry/Projects/pnnh/babel/README.md) 中“6 万词级英文保护”等规模表述与实测新版表层词形规模对齐，并核对本清单全部任务已勾选

---

## Dependencies & Execution Order

### Phase & Story Dependencies

```text
Phase 1 (T001)
   └─▶ Phase 2 [US2] (T002 ─▶ T003 ─▶ T004)
          └─▶ Phase 3 [US1] (T005 ─▶ T006 ─▶ T007)
                 ├─▶ Phase 4 [US3] (T008, T009 ─▶ T010)
                 └─▶ Phase 5 (T011, T012)
```

### Parallel Opportunities

- `T005`（编写 Python 构建脚本）与 `T002`/`T003`（C++ `EnglishWordList` 升级）可并行；
- Phase 4 中 `T008`（`CMakeLists.txt`）、`T009`（`DictionaryPaths.h`）以及 Phase 5 中 `T012`（`README.md`）互不阻塞，可并行实施。

### Implementation Strategy (MVP First)

1. 优先完成 `T001`–`T007`，率先实现新版 `10–12 万` 表层词形词表 + 真实词频权重加载与完整覆盖回归测试；
2. 紧接着完成 `T008`–`T010`（版本哨兵热更新整合），最后执行 `T011`–`T012` 完成全量编译与性能验证。

### Format Validation

- 全部 12 项任务严格遵守 `- [ ] TXXX [P?] [US?] 描述 + 文件路径` 清单规范；Phase 1 与 Phase 5 不带 `[US]` 标签，US1/US2/US3 任务均准确关联对应用户故事与精确路径。
