# Feature Specification: 英文表层词形词表扩容与真实词频权重支持（方案 A+C）

**Feature Branch**: `025-english-wordform-dict-upgrade`

**Created**: 2026-12-10

**Status**: Draft

**Input**: 用户确认采用「方案 A + C」升级随包英文词表与加载权重机制：
1. 将当前基于 COCA 60000 词元（Lemma）的 5.4 万词表升级为 10–12 万真实语料表层词形（Wordforms，涵盖全部不规则与规则屈折变形），并补充现代开发/职场高频词与缩写、保留 COCA 词元作为兜底并集；
2. 升级 `EnglishWordList` 支持 `word<TAB>weight` 真实词频权重解析与排序，同时 100% 向后兼容纯单列 `word` 格式；
3. 将新版英文词表及许可致谢纳入随包词库版本哨兵热更新同步机制。

**语言（宪章《语言与文档规范》）**：用户故事、验收场景、功能需求、成功标准等说明性文字 MUST 使用简体中文；类名、路径、协议等技术标识可保留英文。

## User Scenarios & Testing *(mandatory)*

### User Story 1 - 10–12 万真实表层词形与现代科技高频词覆盖 (Priority: P1)

作为使用 Babel 进行日常英语沟通、开发讨论与写作练习的用户，当我输入高频不规则变形（如 `is`、`are`、`was`、`were`、`been`、`went`、`gone`、`writes`、`wrote`、`bought`、`children`、`mice`）、规则变形（如 `systems`、`developers`、`implementing`、`analyzing`）或常见技术与职场缩写（如 `api`、`sdk`、`cli`、`ui`、`ux`、`ip`、`ai`、`llm`、`async`、`config`、`docker`、`github`、`refactor`、`webhook`）时，我希望快流引擎能像保护原基础动词一样精确识别为英文并展示高频前缀补全，不再因词表只存词元原型（Lemma）而遗漏大量真实常用词形。

**Why this priority**: 当前随包英文词表虽然名义 6 万行（实际去重 53,968 条），但因按词元原型归并，实测缺失过半日常动词变位、名词复数与科技缩写，导致高频英文保护和渐进补全在日常输入中频繁失效，是提升英文体验的最直接短板。

**Independent Test**: 通过离线构建脚本生成新版 [common-english-words.txt](file:///Users/Larry/Projects/pnnh/babel/babel/content/dictionaries/common-english-words.txt)，使用单元测试与覆盖率检查验证总去重词条数处于 `100,000–120,000` 区间、100% 为干净小写规范英文词形，且抽检的不规则变形、规则变形与现代科技词覆盖率全部达标，输入前缀（如 `implementi`、`develope`、`bough`、`childr`）可准确弹出对应补全候选。

**Acceptance Scenarios**:

1. **Given** 已执行离线可复现构建脚本生成新版 [common-english-words.txt](file:///Users/Larry/Projects/pnnh/babel/babel/content/dictionaries/common-english-words.txt)，**When** 加载至 `EnglishWordList` 或 `FastCorrector`，**Then** 词条规模位于 `100,000` 至 `120,000` 条之间，文件总大小控制在紧凑范围内（< 2.2 MB），且无非 ASCII 乱码、数字或标点噪声。
2. **Given** 用户输入曾全部缺失的常见变形词（`is`/`are`/`was`/`were`/`been`/`goes`/`went`/`gone`/`writes`/`wrote`/`buys`/`bought`/`teaches`/`builds`/`built`/`children`/`mice`/`systems`/`developers`/`implementing`/`analyzing`），**When** `FastCorrector` 构建词格与候选列表，**Then** 所有词元均作为 `ExactEnglish` 候选命中并居于候选首位（不会被拼音/国罗候选压过）。
3. **Given** 用户输入常用技术与职场词及缩写（如 `api`/`sdk`/`cli`/`ui`/`ux`/`ip`/`ai`/`llm`/`docker`/`github`/`async`/`config`/`refactor`/`frontend`/`backend`/`webhook`），**When** `FastCorrector` 检索候选，**Then** 这些词均作为 `ExactEnglish` 命中；同时输入这些词的前缀（如 `bough`、`childr`、`implementi`、`microserv`）时 `PrefixEnglish` 候选正常出现。

---

### User Story 2 - 真实词频权重解析与单列向后兼容 (Priority: P1)

作为依赖候选排序精准度的用户与开发者，我希望词表能够携带真实语料词频权重（`word<TAB>weight`），由 [EnglishWordList](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/EnglishWordList.h) 直接解析并作为精确命中及前缀补全候选排序依据；同时保留对已有纯单列 `word` 格式文件的 100% 向后兼容，确保所有旧测试与外部自定义词表无需修改即可正常工作。

**Why this priority**: 仅靠行号线性递减无法体现真实语料中超高频功能词（`the`/`is`/`was`）与低频变形词之间数量级差异，引入两列真实权重可直接提升前缀补全前几项命中率及后续上下文重排基准分。

**Independent Test**: 编写 `EnglishWordListTest` 单元测试分别测试：乱序输入的 `word<TAB>weight` 文件能按权重严格降序建表并在 `queryByPrefix` 返回最高权重匹配；包含 `#` 注释与空行的文件被安全忽略；无权重列的单列文件与混合行（有的带权重、有的不带）仍按兼容规则正常解析。

**Acceptance Scenarios**:

1. **Given** 输入文件包含 `#` 注释行、空行及 `word<TAB>weight` 两列记录（即使文件行序未按权重严格预排），**When** 调用 `EnglishWordList::loadFromFile()`，**Then** 注释与空行被正确跳过，所有合法单词均被转小写去重加载，`wordWeight()` 返回解析到的真实正权重，且同名冲突保留较高权重。
2. **Given** 某节点存在多条前缀匹配且携带不同真实权重，**When** 调用 `queryByPrefix()`，**Then** 返回候选严格按真实权重降序排列（如 `develop` / `developed` / `developing` / `developer` 按实际使用频次排序，而非仅看字母序或粗略词元行号）。
3. **Given** 输入文件仍为既有纯单列 `word` 格式（或通过 `EnglishWordList::fromWords(...)` 构造），**When** 调用加载与查询接口，**Then** 行为与权重递减顺序与现有全部契约完全一致，无一回归失败。

---

### User Story 3 - 随包英文词表纳入版本哨兵热更新同步 (Priority: P2)

作为已经安装过旧版 Babel 的升级用户，我希望应用启动后能够通过随包词库版本哨兵自动把本地数据目录里旧的 5.4 万 COCA 词表无缝更新为新版 10–12 万表层词形表，无需手工删文件或重装数据目录，且不覆盖用户的个人选词记忆或自定义中文词典。

**Why this priority**: 若沿用现有的首次存在即跳过策略，已安装过旧版本的真实用户设备将永远停留在缺失 `is/was/went` 的旧词表上，新词表无法触达存量用户。

**Independent Test**: 在临时目录先写入旧版占位 `common-english-words.txt` 与旧 `.bundled-dict-version`，运行版本哨兵同步逻辑后验证 `common-english-words.txt` 与 `NOTICE-english-wordfreq.txt` 已被覆盖更新且新版本哨兵已写入，而目录内模拟的用户 `user_lexicon.sqlite3` 与自定义 `*.dict.yaml` 保持原封不动。

**Acceptance Scenarios**:

1. **Given** 用户约定词库目录存在旧版 `.bundled-dict-version`（或缺失哨兵文件）及旧版 `common-english-words.txt`，**When** 新版应用启动执行 `deployBundledDictionariesIfNeeded()`，**Then** 内嵌的 `common-english-words.txt` 与 `NOTICE-english-wordfreq.txt` 随其他随包词库一并覆盖更新并写入新版本号。
2. **Given** 约定词库目录已写入匹配当前 `DictionaryPaths::kBundledDictionaryVersion` 的哨兵文件，**When** 应用再次启动，**Then** 跳过重复复制与索引重建，保持毫秒级启动速度；用户自定义词库与 `user_lexicon.sqlite3` 全程无损。

---

### Edge Cases

- **非法权重点与异常行防御**：若某行第二列为空、非数字、负数、`<= 0` 或 `NaN/Inf`，`EnglishWordList::loadFromFile()` 应安全降级处理（忽略非法权重并用位置/默认最小正权重兜底或跳过空行），严禁抛出未捕获异常或污染有效权重排序。
- **表内字符清洗边界**：外部语料常含带数字的词（如 `2nd`、`mp3`）、含标点/撇号缩写（如 `i'm`、`don't`）或非拉丁字母（如带重音符号的法/西语借词）；构建脚本在清洗时仅保留纯 `[a-z]+` 规范英文词形（排除与 `FastCorrector` 分词边界冲突的撇号与非 ASCII 字符），同时保证不会引入明显单字母噪声除 `a`/`i` 外（单字母保留 `a`, `i` 与少数常用独立缩写如需要或限定长度 `>= 2` 加上 `a`, `i`）。
- **重复词合并策略**：当 `wordfreq`、技术词补充表与 `COCA60000` 并集出现同一小写单词时，取保留优先级明确且最高权重仅存一份记录，避免膨胀与 Trie 重复。
- **快流内存与构建耗时的边界**：从 5.4 万扩容至约 11–12 万条时，`FastCorrectorRealDictionaryPerformanceTest` 与启动构建耗时仍须保持流畅（加载耗时百毫秒级、单次击键建格远小于毫秒级阈值）。

## Requirements *(mandatory)*

### Functional Requirements

- **FR-001（离线可复现构建脚本）**: 新增离线构建脚本 [build_english_wordforms.py](file:///Users/Larry/Projects/pnnh/babel/dicts/scripts/build_english_wordforms.py)，基于开源 `wordfreq` 真实语料表层词形及 Zipf 词频、辅以精选现代 IT/科技/职场高频词白名单及原 [COCA60000.txt](file:///Users/Larry/Projects/pnnh/babel/dicts/COCA60000.txt) 兜底去重并集，产出约 `100,000–120,000` 条干净规范英文表层词形（含不规则及规则屈折变形）。
- **FR-002（词形清洗与许可声明）**: 构建脚本 MUST 过滤非 `[a-z]+` 字符、过滤长度 `== 1` 但非 `a`/`i` 的无效单字母噪声（2 字母以上正常保留常见双字母词与技术缩写）、按权重严格降序输出带 `#` 注释头与 `word<TAB>weight` 格式的 [common-english-words.txt](file:///Users/Larry/Projects/pnnh/babel/babel/content/dictionaries/common-english-words.txt)，并在同目录生成对应开源许可声明 [NOTICE-english-wordfreq.txt](file:///Users/Larry/Projects/pnnh/babel/babel/content/dictionaries/NOTICE-english-wordfreq.txt)。
- **FR-003（`EnglishWordList` 两列权重解析与兼容）**: 升级 [EnglishWordList.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/EnglishWordList.h) 与 [EnglishWordList.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/EnglishWordList.cpp)：
  - 跳过空行与 `#` 开头注释行；
  - 优先按空白/制表符切分为 `word` 与可选 `weight`：存在合法正浮点数 `weight` 时直接使用该权重，不存在第二列时向后兼容旧单列降序赋权；
  - 去重（同名保留最高权重）后按 `weight` 降序稳定排序再构建前缀 Trie 与 `topIndices` 缓存，保证 `queryByPrefix()` 严格按真实权重返回最优补全。
- **FR-004（随包打包与版本哨兵同步）**: 将 [common-english-words.txt](file:///Users/Larry/Projects/pnnh/babel/babel/content/dictionaries/common-english-words.txt) 与 `NOTICE-english-wordfreq.txt` 纳入 [babel/CMakeLists.txt](file:///Users/Larry/Projects/pnnh/babel/babel/CMakeLists.txt) 与 [main.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/main.cpp) 的 `deployBundledDictionariesIfNeeded()` 版本哨兵同步资产清单，并更新 [DictionaryPaths.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/DictionaryPaths.h) 中的 `kBundledDictionaryVersion`，确保版本升级时自动覆盖旧英文词表而不触碰用户词典与 `user_lexicon.sqlite3`。
- **FR-005（全量测试与覆盖验证）**: 在 [EnglishWordListTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/fastpath/EnglishWordListTest.cpp) 补充两列权重解析、注释忽略、非法权重容错、前缀排序与真实随包词表抽检测试（不规则变形、规则变形、现代 IT 缩写与总规模区间 `100,000–120,000`），并保证 `FastCorrectorTest` 与 `FastCorrectorRealDictionaryPerformanceTest` 全部通过。

### Key Entities

- **表层词形权重词表 (`common-english-words.txt`)**：每行 `word<TAB>weight` 组成的规范英文词形词频表，含 `#` 元数据注释行，支持跨平台直接分发。
- **`EnglishWordList` 前缀检索结构**：内存中的小写化哈希权重映射与支持真实权重降序缓存的 ASCII 前缀 Trie。

### Out of Scope

- **不改变快流默认输出策略**：继续维持策略 A（未手动选词默认保留用户输入原文，不新增唯一候选自动转中文或自动篡改英文规则）。
- **不改动中文词库与拼音/国罗/小鹤方案**：不修改 `8105.dict.yaml`、`base.dict.yaml`、`ext.dict.yaml` 或 `schemes/`。
- **不引入运行时外部依赖**：C++ 运行时不引入 Python、`wordfreq` 或任何网络请求，仅在构建/更新词表时离线使用生成脚本。
- **不改动慢流提示词与 UI 布局**。

## Success Criteria *(mandatory)*

### Measurable Outcomes

- **SC-001（表层词形规模与干净度）**: 新版 `common-english-words.txt` 去重后收录 `100,000–120,000` 条干净 `[a-z]+` 英文词形，无乱码、无数字杂质、文件体积 < `2.2 MB`。
- **SC-002（高频变形与开发词命中率）**: 先前抽检缺失的全部高频不规则变形（`is/are/was/were/been/goes/went/gone/writes/wrote/buys/bought/teaches/builds/built`）、规则变形（`develops/developers/studies/systems/children/mice/happier/happiest/analyzes/analyzing/implements/implementing`）与现代技术高频词（`api/sdk/cli/ui/ux/ip/ai/llm/docker/github/async/config/refactor/frontend/backend/webhook`）实现 **100% 精确命中**。
- **SC-003（加载性能与向后兼容）**: 全部 CMake 目标编译成功，全量 CTest（含 `EnglishWordListTest`、`FastCorrectorTest`、`FastCorrectorRealDictionaryPerformanceTest`）**100% PASS**；单列与两列格式全兼容，双语热更新与单次键入性能不退化。

## Assumptions

- `uv` 工具在本机可用（可通过 `uv run --with wordfreq python3 ...` 离线生成可复现词表，后续 CMake 编译与打包仅直接嵌入生成好的静态资产 `common-english-words.txt`，构建/运行环境无需 `wordfreq`）。
- 现行 [FastCorrector.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.cpp#L158-L161) 已使用 `std::max(1000.0, m_commonEnglishWords.wordWeight(lowerToken))` 处理 `ExactEnglish`，且使用 `std::max(1.0, match.weight)` 处理 `PrefixEnglish`（第 303 行）；将 Zipf 词频平滑映射到正向合理区间（如 `100.0` 到 `10,000,000.0` 或直接保留缩放后真实词频值）可与既有权重缩放保持完美和谐，并在 `data-model.md` 中固化精确计算公式。
