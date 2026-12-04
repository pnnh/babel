# Phase 0 技术调研：`018-multi-scheme-compact-dict`

**Branch**: `018-multi-scheme-compact-dict` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/018-multi-scheme-compact-dict/spec.md)

---

## 1. 白霜 `1.0.6` Top 10 万裁剪策略与随包资产目录隔离

- **数据源统计**：全量白霜 `1.0.6`（`temp/rime-frost-1.0.6/cn_dicts/`，已对齐至 `dicts/`）共含 `8105.dict.yaml`（`8,529` 条、`8,139` 字）、`base.dict.yaml`（`365,756` 条）与 `ext.dict.yaml`（`235,580` 条，含 1 条上游缺空格畸形行 `均订\tjunding`）。
- **合并排序截断 Top 100,000**：由离线脚本 `dicts/scripts/export_bundled_dicts.py` 读取全量白霜 `base + ext`（跳过 `len(word) != len(py.split())` 的畸形行并按 `(word, py)` 去重保留最高权重），按统一 7 亿语料权重降序取前 `100,000` 词（实测约含 `base` `86,465` 条 + `ext` `13,535` 条，累计覆盖原语料总权重 **`92.24%`**，截断权重阈值 `169`）。
- **随包文件切分**：
  - 全拼随包根目录（[babel/content/dictionaries/](file:///Users/Larry/Projects/pnnh/babel/babel/content/dictionaries/)）：保留 `8105.dict.yaml` 全量单字与按来源分拆或合并写入的 Top 10 万词表（保持既有 `base.dict.yaml` + `ext.dict.yaml` 文件名使旧环境部署与现有单测路径 100% 平滑过渡：`base.dict.yaml` 写入 Top 10 万中源自基础词库的条目，`ext.dict.yaml` 写入 Top 10 万中源自扩展词库的条目，两者合计恰好 `100,000` 条！）。
  - **为什么保留 `base.dict.yaml` + `ext.dict.yaml` 双文件名而非改为单个文件？**
    1. 保持 [main.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/main.cpp) 既有随包核心文件清单及 [FastCorrectorRealDictionaryPerformanceTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/fastpath/FastCorrectorRealDictionaryPerformanceTest.cpp) 对 `ext.dict.yaml` 词频梯度校验的连续性；
    2. 升级覆盖写入时天然用新版紧凑 `base.dict.yaml` + `ext.dict.yaml` 覆盖老版本地 16.8 MB 大文件，不遗留旧大文件在 `dictionaries/` 根目录被 `RimeDictLoader` 误扫！
  - **辅助方案子目录隔离**（`babel/content/dictionaries/schemes/`）：
    - `xiaohe_shapes.tsv`（仅提取覆盖白霜 `8105` 的 `8,139` 字，约 `65 KB`）；
    - `gwoyeu_radicals_8105.dict.yaml`（源自 `dicts/gwoyeu_radicals/gwoyeu_radicals_8105.dict.yaml`，`9,474` 条，约 `145 KB`）；
    - `gwoyeu_radicals_top30k.dict.yaml`（依据 `dicts/gwoyeu_radicals/gwoyeu_radicals_base.dict.yaml` 与 `gwoyeu_radicals_ext.dict.yaml` 合并按权重降序取 Top `30,000` 词，与小鹤 Top 3 万词汇池对齐，约 `1.0 MB`）。
    - **关键隔离设计**：[RimeDictLoader::loadDictionaryDirectory()](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/RimeDictLoader.cpp) 仅非递归枚举 `dictionaries/` 顶层 `*.dict.yaml`（`directory_iterator`，非 `recursive_directory_iterator`），因此将 `gwoyeu_radicals_*.dict.yaml` 置于 `dictionaries/schemes/` 下**绝不会**被误写入主全拼 `dictionary_entry` SQLite 表，也不会污染仅开全拼用户的候选列表。

---

## 2. 小鹤四码运行时派生与 `DictionaryEntry::pinyinSyllables` 扩展

- **问题发现**：既有 `DictionaryEntry`（见 [DictionarySchema.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/DictionarySchema.h)）仅存储去除音节空格的 `pinyinFull`（如 `"xian"` / `"fangan"`）与首字母缩写 `pinyinAbbrev`，一旦入库就会丢失音节切分边界，导致两字词 `"西安"`（`xi an` → `xian`）无法准确拆回 `sp(xi) + sp(an)`，而会误当作 `"先"` 或 `"fan + gan"`。
- **方案**：在 `DictionaryEntry` 末尾新增字段 `std::string pinyinSyllables`（保持默认空串并置于结构体末尾，确保既有 4/5 字段聚合初始化源码 100% 兼容），并在 `RimeDictLoader::parseDictionaryFileContent()` 中保留原始空格分隔规范拼音串（例如 `"zhong guo"`、`""` 单音节可等于 `"zhong"`），同时扩展 `dictionary_entry` SQLite 表增加 `pinyin_syllables TEXT NOT NULL DEFAULT ''` 列（通过随包版本哨兵升级至 `"rime-frost-1.0.6-compact-100k"` 自动删除重建旧库；对测试内复用老表的场景额外在 `ensureDictionarySchema()` 补 `ALTER TABLE` 兜底检查）。
- **C++ `XiaoheEncoder` 与按需派生**：
  - 复用已验证的 [build_xiaohe_dict.py](file:///Users/Larry/Projects/pnnh/babel/dicts/xiaohe/scripts/build_xiaohe_dict.py) 双拼映射表与 4 码规则（2 字词 `sp(A)+sp(B)`、3 字词 `sp(A)[0]+sp(B)[0]+sp(C)`、4+ 字词 `sp(A)[0]+sp(B)[0]+sp(C)[0]+sp(Z)[0]`）；
  - 从随包 `schemes/xiaohe_shapes.tsv` 读取单字 2 位鹤形编码列表，与 `m_entries` 中全部单字（`isSingleChar` / 单音节 UTF-8 1 字）组合出单字四码；
  - 将 `m_entries` 中非单字词条按 `frequencyWeight` 降序取前 `30,000` 条，若 `pinyinSyllables` 含有效空格分隔音节且与汉字字数一致（排除英文/自定义无音节标记词），用 `XiaoheEncoder::encodeWord()` 生成四码词；
  - 仅在 `options.enableXiaohe == true` 时构建 `m_xiaoheTrie`（关闭或析构时置空释放，零空闲内存占用）。
  - 注意：`m_xiaoheTrie` 也写入精确查询与渐进前缀检索（四码输入期间允许按 `maxPrefixOverreach` 或 `2-3` 码渐进提示四码候选，方便学习小鹤辅助码记忆）。

---

## 3. 国罗+部首加载、多方案候选排序与 `ContextReranker` 兼容性

- **国罗+部首按需加载**：
  - 复用 [RimeDictLoader::parseDictionaryFileContent()](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/RimeDictLoader.cpp) 直接解析 `schemes/gwoyeu_radicals_8105.dict.yaml` 与 `schemes/gwoyeu_radicals_top30k.dict.yaml`（纯内存读取与 `PinyinTrie` 构建，仅耗时 `< 40 ms`，无需占用全拼 SQLite）；
  - 注意 `RimeDictLoader` 解析词条时会自动把带空格的多字国罗码拼成无空格连续 `pinyinFull`（如 `"baanslc chyuanm"` → `"baanslcchyuanm"`），因此既支持用户逐字打 `"baanslc"`（单字表）、也支持连续拼写 `"baanslcchyuanm"`（词组表前缀/精确命中）。
  - 仅在 `options.enableGwoyeuRadicals == true` 时构建 `m_gwoyeuTrie`。
- **`CandidateEntry::Source` 扩展与排序优先级**：
  - 精确层固定顺序（严格遵循用户拍板决策）：
    1. `ExactEnglish`（精确英文单词）
    2. `ExactGwoyeuChar` → `ExactGwoyeuWord`（精确国罗+部首单字 / 词组）
    3. `ExactPinyinChar` → `ExactPinyinWord`（精确全拼单字 / 词组）
    4. `ExactXiaoheChar` → `ExactXiaoheWord`（精确小鹤单字 / 词组）
  - 渐进前缀层（当 `enablePrefixPrediction && lowerToken.size() >= 2` 且 `maxPrefixOverreach > 0`）：
    - 保持现有第 1 页跨桶公平配额机制：若开启国罗+部首或小鹤，可将前缀候选并入前缀桶（`PrefixEnglish` → `PrefixGwoyeuChar/Word` → `PrefixPinyinChar/Word` → `PrefixXiaoheChar/Word`）；对**相同 `surfaceForm` 且同在当前输入下由多个方案同时精确/前缀命中**时（例如精确层已产出同一汉字），按**更高优先级方案的 `displayText` 保留一次并去重 `surfaceForm`**? Wait——注意现有 `FastCorrector.cpp` 第 84 行去重键是 `display`（即 `"<编码> <汉字>"`），而 `spec.md` FR-007 要求：“同一页面内不得重复输出同一语义候选项”。对于不同编码方案对同一单音节拼写恰好对应同一个汉字（例如某些轻声/无后缀词或英文无碰撞），若按 `(surfaceForm, matchedCode)` 不同或按 `surfaceForm` 去重：
    - 在精确层按 `seenExactSurfaces` 对 `(surfaceForm)` 去重，保留高优先级方案（如国罗+部首优于全拼、全拼优于小鹤）对应的首个候选项；渐进前缀层亦跳过已在精确层或更高优先级前缀层出现过的同一 `surfaceForm`（或同 `(surfaceForm, displayText)`）。
    - **零改动重排器验证**：审阅 [StatisticalContextReranker.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/StatisticalContextReranker.cpp)（第 91 行）与 [HybridContextReranker.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/HybridContextReranker.cpp)（第 114 行）确认，两者仅检查 `candidates[i].source == runSource` 保持同源连续区段并在区段内按用户历史/语义微调，不硬编码 `Source` 枚举值，因此新增 `Source` 枚举项后两类重排器均可零改动兼容。

---

## 4. 非英文零歧义分隔符自动直出（`autoResolvedSurface`）

- **用户已拍板交互规则（Q2 选 A）**：
  - 设置页提供独立开关“无歧义编码自动转写”（`autoResolveUnambiguous`）；首次用户开启“国语罗马字+部首”或“小鹤音形”且尚未手动调整过该开关时，自动联动将其设为 `true`，此后遵循用户自主选择持久化。
  - **仅当输入分隔符结束该词元时才触发直出**：在 [FastCorrector::buildLattice()](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.cpp) 中，对于 `spans[idx]`，**是否已由后续分隔符/空白封闭**的判定为：
    - `!spans[idx].isPunctuation` 且 `idx != lattice.currentTokenIndex` 且 `spans[idx].end < rawInput.size()`（即 `rawInput` 中紧随该词元之后已输入了空白、标点或其他内容，不再处于末尾无尾随分隔符的未完成状态；同时若用户在 `FastCorrector::correct(raw)` 未传光标位置 `cursorPosition == -1` 调用时，同样仅对 `spans[idx].end < rawInput.size()` 的已封闭词元生效，未敲空格前的尾词保持编辑态！）。
    - 若用户按 Backspace 删掉末尾空格使光标落回该词元上（`idx == currentTokenIndex` 且/或 `span.end == rawInput.size()`），下一帧 `buildLattice()` 自然不再满足封闭条件，`autoResolvedSurface` 置空，立刻无缝恢复显示原始编码字母以便修改！
- **4 条严格零歧义直出判定条件**（必须全部满足才置入 `cell.autoResolvedSurface`）：
  1. `m_options.autoResolveUnambiguous == true` 且 (`m_options.enableGwoyeuRadicals || m_options.enableXiaohe`)；
  2. `looksLikeLatin(token)` 为真且 `m_commonEnglishWords.contains(lowerToken)` 为 **false**（若同时开启英文防护且命中英文词表如 `code`/`data`/`for`/`get`，**绝不自动直出**）；
  3. 当前词元存在精确辅助方案命中（`!exactGwoyeuHits.empty() || !exactXiaoheHits.empty()`——仅全拼本身命中的词元永不免选自动直出）；
  4. **全局已开启方案下无重码且无跨方案异字冲突**：在全部已启用中文方案（包含已开启的全拼、国罗+部首、小鹤音形）返回的所有精确命中结果中，收集到的独立 `surfaceForm` 集合大小**严格等于 `1`**。
     - 示例验证：`jey`（仅国罗精确命中唯一汉字 `"这"`，非英文、全拼/小鹤均无命中）→ 独特 `surfaceForm` 集合为 `{"这"}`，集合大小 `= 1` → 敲空格后直出 `"这"`；
     - `zhao`（同时开启全拼与小鹤）→ 精确全拼命中 `"找"/"着"` + 精确小鹤命中 `"藏獒"`，集合大小 `> 1` → 不直出，保持策略 A；
     - `code` → 命中 `m_commonEnglishWords` → 即使只开启小鹤也绝不直出，保持 `"code"`。
- **渲染与候选清理兼容性**：
  - `PinyinLatticeCell` 提供 `QString autoResolvedSurface;` 与辅助方法 `const QString &effectiveSurface() const { return !manualOverride.isEmpty() ? manualOverride : (!autoResolvedSurface.isEmpty() ? autoResolvedSurface : originalToken); }`。
  - [PinyinLattice::toDisplayText()](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/PinyinLattice.cpp)、`SessionController::rebuildDebugPreviewText()`、`SessionController.cpp` `buildContextWindow()` 统一改为读取 `cell.effectiveSurface()`，并确保被自动直出的汉字同样作为前文上下文参与后续词元的 `ContextReranker` 二元统计/神经重排！
  - 用户点击“手动选词”（`applyManualCandidateSelection()`）写 `manualOverride` 仍高于 `autoResolvedSurface`（即允许用户在回退纠偏或显式点选后覆盖结果）。

---

## 5. 设置页独立开关与 `QSettings` 持久化

- **持久化方案**：使用 Qt6 原生 `QSettings(QStringLiteral("Babel"), QStringLiteral("Babel"))`（或沿用应用 `QCoreApplication::setOrganizationName`/`setApplicationName` 默认无参数 `QSettings`；在单元测试中可通过注入测试用开关接口或隔离构造参数测试，不污染本机真实配置）。
  - 键设计（全部归入 `inputSchemes/` 组）：
    - `inputSchemes/pinyinEnabled`（默认 `true`）
    - `inputSchemes/xiaoheEnabled`（默认 `false`）
    - `inputSchemes/gwoyeuEnabled`（默认 `false`）
    - `inputSchemes/autoResolveUnambiguous`（默认 `false`）
    - `inputSchemes/autoResolveUserTouched`（默认 `false`）
- **联动与兜底行为**：
  - 当 `setXiaoheEnabled(true)` 或 `setGwoyeuEnabled(true)` 首次被触发（由 `false` → `true`）且 `autoResolveUserTouched == false` 时，自动将 `autoResolveUnambiguous` 设为 `true`（FR-010 联动默认开启）；
  - 当用户显式调用 `setAutoResolveUnambiguous(...)` 时标记 `autoResolveUserTouched = true`，尊重用户主动关闭/开启决策；
  - **全关闭兜底防护**：当某开关试图置为 `false` 导致 `pinyinEnabled`、`xiaoheEnabled`、`gwoyeuEnabled` 三者全部为 `false` 时，拒绝关闭最后剩余的方案并保持其为 `true`（避免中文检索完全失效，对应 Edge Cases 兜底）。
- **轻量实时重建与开关即时生效**：
  - 将全拼词汇 `m_productionDictionaryEntries` 与扩展资源目录路径保存在 `SessionController` 内；当设置页切换任意方案开关或直出开关时，仅重设 `FastCorrectorOptions` 并重新构建轻量 `FastCorrector` 内存索引（10 万全拼 + 3 万辅助索引耗时 `< 150 ms`，不触发任何 SQLite 重刷与缓慢 IO），随后立即对当前草稿（若有）重新运行 `submitKeystrokes()` 并通知 QML 更新候选。

---

## 6. GPLv3 / LGPL-3.0 开源合规更新

- [NOTICE-rime-frost.txt](file:///Users/Larry/Projects/pnnh/babel/babel/content/dictionaries/NOTICE-rime-frost.txt)：补充说明随包 `base.dict.yaml` 与 `ext.dict.yaml` 系基于 `gaboolic/rime-frost 1.0.6` 按 7 亿语料词频统一截断前 10 万条词（GPLv3 允许合理裁切并在修改说明中标注衍生来源）；同步列出 `schemes/xiaohe_shapes.tsv` 鹤形数据来源（`boomker/rime-fast-xhup`，LGPL-3.0）及 `schemes/gwoyeu_radicals_*.dict.yaml` 来源（康熙部首后缀基于 `Unihan kRSUnicode` 与白霜词库派生）。
- [SettingsPanel.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/SettingsPanel.qml)：在顶部/适当区域新增“中文输入方案”分组卡片（含全拼、小鹤音形、国语罗马字+部首 3 个开关 + “无歧义编码自动转写”开关），并将底部开源声明文本补充精简词库与 `xiaohe_shapes.tsv` / 国罗+部首来源说明。
