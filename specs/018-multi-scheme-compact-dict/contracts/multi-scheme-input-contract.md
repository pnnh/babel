# 接口与行为契约：`018-multi-scheme-compact-dict`

**Branch**: `018-multi-scheme-compact-dict` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/018-multi-scheme-compact-dict/spec.md)

---

## 一、随包资产部署与版本升级同步契约

1. **随包目录布局**：
   - 主全拼根目录 [babel/content/dictionaries/](file:///Users/Larry/Projects/pnnh/babel/babel/content/dictionaries/) 仅包含：`8105.dict.yaml`、`base.dict.yaml`、`ext.dict.yaml`（合计 `8105` 单字 + `100,000` 合并 Top 权重词汇）、`common-english-words.txt`、`LICENSE-rime-frost.txt`、`NOTICE-rime-frost.txt`。
   - 辅助方案子目录 `babel/content/dictionaries/schemes/` 包含：`xiaohe_shapes.tsv`、`gwoyeu_radicals_8105.dict.yaml`、`gwoyeu_radicals_top30k.dict.yaml`。
2. **版本升级同步**：
   - `DictionaryPaths::kBundledDictionaryVersion = "rime-frost-1.0.6-compact-100k"`。
   - 应用启动（桌面工作台或 `--daemon`）执行 `deployBundledDictionariesIfNeeded()` 时，通过 `RimeDictLoader::needsBundledDictionarySync()` 校验根目录 5 个核心文件及 `schemes/` 下 3 个辅助文件均存在且 `.bundled-dict-version` 匹配；若缺失或版本不符：
     1. 覆盖写入上述随包文件并创建 `schemes/` 子目录；
     2. 调用 `RimeDictLoader::resetDictionaryIndexDatabase()` 清理旧 `dictionary.sqlite3` 及 `-wal`/`-shm`；
     3. 仅当全部拷贝与清理均未失败时，写入新版 `.bundled-dict-version`。
   - **绝对保留边界**：升级与清理过程 MUST NOT 删除或修改 `user_lexicon.sqlite3`、`common-english-words.txt`、`static-bigrams.tsv` 及用户在 `dictionaries/` 下自行放置的其他 `*.dict.yaml`。

---

## 二、`FastCorrector` 多方案索引、查表与固定优先级排序契约

1. **按需索引生命周期**：
   - `FastCorrector` 构造支持传入主全拼条目（含可选 `pinyinSyllables`）、英文词表、可选预加载的国罗+部首条目与小鹤单字鹤形映射表、以及 `FastCorrectorOptions`。
   - 若 `options.enablePinyin == false`，`m_trie` 保持为空，不响应全拼检索；
   - 若 `options.enableXiaohe == true`，使用 `XiaoheEncoder` 从全部单字与主全拼条目中按权重降序前 `30,000` 条多字词动态派生并构建 `m_xiaoheTrie`（关闭时不构建）；
   - 若 `options.enableGwoyeuRadicals == true`，将国罗+部首条目构建至 `m_gwoyeuTrie`（关闭时不构建）。
2. **精确匹配固定优先级（用户拍板顺序）**：
   对于任意纯 ASCII 字母词元，精确匹配结果严格按以下顺序追加：
   1. `ExactEnglish`（若 `enableEnglishCandidates` 为真且命中英文常用词表）；
   2. `ExactGwoyeuChar` → `ExactGwoyeuWord`（若 `enableGwoyeuRadicals` 为真）；
   3. `ExactPinyinChar` → `ExactPinyinWord`（若 `enablePinyin` 为真）；
   4. `ExactXiaoheChar` → `ExactXiaoheWord`（若 `enableXiaohe` 为真）。
   - **同表面去重**：按上述精确优先级依次追加时维护 `seenExactSurfaces`，若同一汉字/词条已被高优先级方案精准输出，低优先级方案的重复汉字不再次占位。
3. **渐进前缀与首页配额**：
   - 当 `enablePrefixPrediction && lowerToken.size() >= 2 && options.maxPrefixOverreach > 0` 时，依次从各已开启检索树采集真前缀候选（`PrefixEnglish` → `PrefixGwoyeu` → `PrefixPinyin` → `PrefixXiaohe`），跳过已在精确层或更高层前缀出现的相同 `surfaceForm`（或相同展示串）。
   - 保持 9 槽/页分页及最多 `90` 条上限；当第 1 页精确匹配未满 9 项时，对非空前缀类别桶按基础配额（每桶至多 `3` 条）公平填入后再按优先级顺延补满。

---

## 三、分隔符触发“非英文零歧义”快流自动直出契约

1. **前置触发时机（用户拍板 Q2 选 A）**：
   - 词元 `spans[idx]` 处于 `spans[idx].end < rawInput.size()`（用户已在该词元后敲下空格或词边界标点分隔符结束输入）且 `static_cast<int>(idx) != lattice.currentTokenIndex`（当前光标不再落于该词元上编辑）。
2. **四重安全判定条件（全部成立才写入 `cell.autoResolvedSurface`）**：
   - `options.autoResolveUnambiguous == true` 且至少启用了 `enableGwoyeuRadicals` 或 `enableXiaohe`；
   - 词元为纯 ASCII 字母且 `!m_commonEnglishWords.contains(lowerToken)`（凡命中高频英文词表如 `code`/`data`/`for`/`get` 者绝对禁止自动直出）；
   - 该词元至少命中 `ExactGwoyeu*` 或 `ExactXiaohe*` 之一（纯全拼独自命中绝不直出）；
   - 汇总全部已开启中文方案（`Gwoyeu` + `Pinyin` + `Xiaohe`）对 `lowerToken` 返回的**所有精确命中条目**，去重后的不同 `surfaceForm` 总数**严格等于 `1`**（存在同码多词或跨方案同码异字时一概不直出）。
3. **生效渲染与回删可逆性**：
   - `PinyinLatticeCell::effectiveSurface()` 按 `manualOverride > autoResolvedSurface > originalToken` 解析，并由 `PinyinLattice::toDisplayText()`、`toAnnotatedPromptText()`、`SessionController::rebuildDebugPreviewText()` 与 `buildContextWindow()` 统一使用；
   - 用户回删空格使光标退回该词元时，不再满足前置触发条件，`autoResolvedSurface` 为空并无感还原为原始编码字母。

---

## 四、`SessionController` 属性与 `SettingsPanel.qml` 交互契约

`SessionController` 新增以下 `Q_PROPERTY` 与持久化规范（通过 `QSettings` 读写）：

| 属性 | 类型 | 默认值 | 说明 |
| :--- | :--- | :--- | :--- |
| `pinyinSchemeEnabled` | `bool` | `true` | 全拼开关（读写并持久化） |
| `xiaoheSchemeEnabled` | `bool` | `false` | 小鹤音形开关（首次开启时若未触碰自动转写开关则联动开启 `autoResolveUnambiguous`） |
| `gwoyeuSchemeEnabled` | `bool` | `false` | 国罗+部首开关（首次开启时若未触碰自动转写开关则联动开启 `autoResolveUnambiguous`） |
| `autoResolveUnambiguousEnabled` | `bool` | `false` | “无歧义编码自动转写”开关（用户显式操作后标记 `userTouched` 并持久化） |

- **全关闭兜底**：任一 setter 若会导致上述三个方案开关同时为 `false`，直接忽略该关闭操作（或保留当前开启状态）并发出信号通知 QML 维持选中，确保中文输入方案至少启用 1 项。
- **实时生效**：开关变更后，仅在内存基于已缓存的主全拼词表与 `schemes/` 资产重建 `FastCorrector`，对现有输入草稿重新执行 `submitKeystrokes()` 并刷新候选项，不重新读写 SQLite。

---

## 五、不变边界（Out of Scope）

- `slowpath/`（`LlmEngine`、`DebounceScheduler`、`ModelCatalog`）、`ipc/`、`macos/`、`UserLexiconStore`、`StatisticalContextReranker`、`HybridContextReranker` 保持零改动；
- 仓库根目录 `dicts/` 下全量白霜派生码表及构建脚本仅新增随包精简导出脚本，不改动任何已生成的全量码表或测试。
