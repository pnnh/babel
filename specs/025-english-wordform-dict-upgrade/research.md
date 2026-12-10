# 技术调研与架构决策: 英文表层词形词表扩容与真实词频权重支持（方案 A+C）

**Feature**: `025-english-wordform-dict-upgrade` | **Date**: 2026-12-10

---

## 1. 现状诊断：COCA 60000 词元（Lemma）表的结构性缺失

### 实测事实
对当前随包英文词表 [common-english-words.txt](file:///Users/Larry/Projects/pnnh/babel/babel/content/dictionaries/common-english-words.txt)（源自 [COCA60000.txt](file:///Users/Larry/Projects/pnnh/babel/dicts/COCA60000.txt)，去重 `53,968` 条）执行实测抽检：
- **不规则动词变形**（抽检 30 词，仅命中 15 词）：缺失 `goes, went, gone, writes, wrote, buys, bought, teaches, builds, built, is, are, was, were, been`。
- **规则屈折变化**（抽检 27 词，仅命中 15 词）：缺失 `develops, developers, studies, systems, children, mice, happier, happiest, analyzes, analyzing, implements, implementing`。
- **现代开发与职场词**（抽检 42 词，仅命中 12 词）：缺失 `api, sdk, cli, ui, ux, ip, ai, llm, docker, github, frontend, backend, async, config, configs, configured, refactor, refactored, refactoring, microservice, microservices, webhook, endpoints, deserialization, benchmarks` 及高频变位 `debugs/debugged/debugging`、`deploys/deploying`。

原因：`COCA60000.txt` 按词汇原型（Lemma）统计，把 `is/are/was/were/been` 统一归并于 `be`，而用户输入英文与前缀补全全部面对的是**表层词形（Wordforms）**。

---

## 2. 语料源、扩充规模与清洗策略（方案 A）

### 数据源与许可选择
选用开源 Python 库 **`wordfreq`**（代码 Apache-2.0，多源语料词频数据 CC-BY-SA 4.0，集成 Wikipedia、OpenSubtitles、Reddit、SUBTLEX、Google Books 等现代真实语料），具备以下优势：
1. **原生按真实表层词形统计**，`is`/`are`/`was`/`went`/`bought`/`children`/`systems` 全部天然具备独立真实 Zipf 词频；
2. **高度贴合现代口语与网络/技术语境**（比仅来自出版物的老词典包含大量现代 IT/开发/日常词形）；
3. **仅在构建脚本离线生成时调用**（可通过 `uv run --with wordfreq python3 dicts/scripts/build_english_wordforms.py` 一键离线复现），**零 C++ 运行时外部依赖**。

### 并集与规模控制（目标 `100,000–120,000` 条）
1. **底层主来源**：从 `wordfreq.iter_wordlist('en', wordlist='large')` 提取英文表层词形及其 `zipf_frequency(word, 'en')`，严格清洗：
   - 仅保留纯小写 ASCII 字母词形 `^[a-z]+$`；
   - 单字母词仅保留真实英文词汇 `a`、`i`（剔除 `b, c, d...` 等孤立字母噪声，避免干扰拼音/首字母输入）；
   - 取清洗后 Zipf 词频最高的前 `105,000` 条表层词形。
2. **现代开发/职场/高频 IT 缩写增补（+精选白名单）**：
   - 补充并保障高频技术词、缩写及高频屈折词形（包含 `api`, `sdk`, `cli`, `ui`, `ux`, `ip`, `ai`, `llm`, `git`, `sql`, `http`, `json`, `yaml`, `yml`, `svg`, `png`, `cpp`, `docker`, `github`, `typescript`, `javascript`, `python`, `rust`, `golang`, `async`, `await`, `config`, `configs`, `configured`, `debug`, `debugs`, `debugged`, `debugging`, `deploy`, `deploys`, `deployed`, `deploying`, `refactor`, `refactored`, `refactoring`, `frontend`, `backend`, `fullstack`, `microservice`, `microservices`, `webhook`, `webhooks`, `endpoint`, `endpoints`, `middleware`, `serialization`, `deserialization`, `benchmark`, `benchmarks` 等），若 `wordfreq` 原频次较低或未入 Top 10.5 万，按高频保底 Zipf（`>= 4.3`）并入。
3. **COCA60000 兜底并集**：
   - 将原 `dicts/COCA60000.txt` 中满足清洗规则但不在上述集合的剩余正规书面词元作为尾部兜底并入，总量控制在 **`100,000–120,000` 条**以内（若并集超出上限 `120,000`，按权重降序截断）。
   - 同时确认不规则与常见规则变形均已入库（构建脚本退出前自动执行断言校验）。

---

## 3. 真实词频权重与单列向后兼容（方案 C）

### 权重尺度分析
查看 [FastCorrector.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.cpp#L158-L161) 与第 303、383–392 行：
- `ExactEnglish` 使用 `std::max(1000.0, m_commonEnglishWords.wordWeight(lowerToken))`；
- `PrefixEnglish` 使用 `std::max(1.0, match.weight)`；
- 最终将同一词格内的英文、国罗、拼音、小鹤候选相加计算 `normalizedWeight = rawWeight / sum`。

为了使新版真实权重与中文词典（`8105`/`base` 约 `1 ~ 660,000`）处于和谐同一数量级，将 `zipf` 映射为线性可比正权重：
$$\text{weight} = \max\left(1,\ \text{round}\left(10^{\text{zipf} - 2.0}\right)\right)$$
- 最高频词 `the`（`zipf ≈ 7.7`）→ 约 `500,000`（与中文顶级词 `就是 662839` 同一量级）；
- 高频不规则词 `is` / `was` / `went`（`zipf ≈ 7.0` / `6.9` / `5.6`）→ `100,000` / `80,000` / `4,000`；
- 中低频有效词（`zipf ≈ 3.0`）→ `10`；
- 纯单列向后兼容（无权重列的文件与 `fromWords(...)`）：延续原 `totalCount - idx` 严格递减逻辑，100% 不破坏既有单测。

### `EnglishWordList` 解析与排序设计
1. 支持单列 `word` 与两列 `word<TAB/SPACE>weight` 混合/统一读取，跳过空行与 `#` 注释行；
2. 遇到同名单词（例如合并来源或大小写不同）：合并为小写并保留较大权重；
3. 读取全部带权重词条后：若存在显式权重，整体按 `(weight DESC, 原始行序 ASC)` 稳定排序后再调用 `buildIndexFromUniqueEntries(...)` 构建哈希表与 ASCII Trie + `topIndices` 缓存（避免词表内部局部未预排导致 `topIndices` 非最优）。

---

## 4. 体积与性能预算

- 11.5 万条 `word<TAB>weight` 文本文件预计约 **`1.6–1.9 MB`**（显著低于中文 `base + ext` 共 11 MB）。
- Trie 仅包含 26 个小写 ASCII 分支，预分配哈希表与扁平 `vector<TrieNode>` 节点，加载预计 < `80ms`；`queryByPrefix` 受 `kDefaultMaxPrefixOverreach = 6` 与 `kCachedTopLimit = 16` 剪枝，对既有 `FastCorrectorRealDictionaryPerformanceTest` 零性能回归。

---

## 5. 热更新同步机制改造

### 现状隐患
在 [main.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/main.cpp#L109-L136) 中，`deployBundledCommonEnglishWordsIfNeeded()` 只要检测到本地 `common-english-words.txt` 存在就直接 `return` 跳过；而 [deployBundledDictionariesIfNeeded()](file:///Users/Larry/Projects/pnnh/babel/babel/main.cpp#L33-L106) 才受 `.bundled-dict-version` 版本哨兵控制执行覆盖更新。

### 改造方案
1. 将 `"common-english-words.txt"` 与 `"NOTICE-english-wordfreq.txt"` 直接加入 `deployBundledDictionariesIfNeeded()` 的 `kBundledFiles[]`（同时把遗漏硬编码 `"8"` 的警告日志改为 `std::size(kBundledFiles)`）；
2. 将 [DictionaryPaths.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/DictionaryPaths.h#L32) 的 `kBundledDictionaryVersion` 升级为 `"rime-frost-1.0.6-gwoyeu-aux-100k-en-120k"`；
3. 简化 `deployBundledCommonEnglishWordsIfNeeded()` 为仅作兜底校验（或由 `deployBundledDictionariesIfNeeded()` 统一部署后若缺失再补，不破坏 `main.cpp` 函数签名）；
4. 同步检查 [babel/CMakeLists.txt](file:///Users/Larry/Projects/pnnh/babel/babel/CMakeLists.txt#L56-L66)：`content/dictionaries/common-english-words.txt` 已在打包清单内，只需新增 `content/dictionaries/NOTICE-english-wordfreq.txt` 确保随 Qt 资源嵌入。
