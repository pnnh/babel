# 技术调研报告：`020-gwoyeu-auxiliary-radical`

**Branch**: `020-gwoyeu-auxiliary-radical` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/020-gwoyeu-auxiliary-radical/spec.md)

---

## 1. 音形分离与 Top 10 万词库扩充的量化依据

对仓库 `dicts/gwoyeu_8105.dict.yaml`（9,474 条，含 1,285 个纯国罗带调音节）、`dicts/gwoyeu_base.dict.yaml`、`dicts/gwoyeu_ext.dict.yaml`（汇总去重并按白霜 `1.0.6` 统一 7 亿语料权重排序）及 `babel/content/dictionaries/` 执行实测对比：

| 方案与词表规模 | 条目数 | 平均码长 | 词频加权码长 | 原生零重码率（加权唯一率） | 撞 6 万英文（词频加权） | 撞全拼异字（词频加权） |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| 旧版 `gwoyeu_radicals_8105` | 9,474 | 5.44 | 5.15 | 100.00% | 107 码（1.52%） | 23 条（0.56%） |
| 旧版 `gwoyeu_radicals_top30k` | 30,000 | 14.10 | 12.52 | 100.00% | 0 码（0.00%） | 0 条（0.00%） |
| **新版纯国罗 `gwoyeu_8105`** | 9,474 | **3.70** | **3.12** | 2.11%（200 条） | 152 码（16.73%） | 2,191 条（42.27%） |
| **新版纯国罗 `gwoyeu_top100k`** | 100,000 | **10.34** | **8.60** | **93.28%**（加权 87.99%） | 60 码（0.07%） | 1,370 条（2.33%） |
| **新版纯国罗 Top 10 万 + 末字形码** | 100,000 | 12.13 / **10.47(按需)** | **8.82(按需)** | **97.57%**（6,715 条重码词中 56.7% 1 键、61.5% ≤2 键消歧） | 极低 | 极低 |

- **决策（`Q1 = A`）**：随包纯国罗词汇由 Top 3 万扩充至 **Top 10 万词**（`schemes/gwoyeu_top100k.dict.yaml`），与全拼 Top 10 万词规模彻底对称；按需输入模式下词频加权码长由旧版 `12.52` 键降至 `8.60`–`8.82` 键（降幅约 `30%–31%`），且 93.28% 的词组无须补充任何形码即可直接空格自动直出。

---

## 2. 声韵尾与形码首字母正交性证明（零 Trie 膨胀）

- **问题**：如果把“纯国罗音码”与“可省形码后缀”（1–4 位辅音）预先展开写进同一个前缀 `PinyinTrie`，不仅条目数会成倍膨胀，而且用户输入短音码前缀时 `queryPrefixSplit()` 会被大量同字形码派生项塞满首页。
- **验证**：检查 [dicts/gwoyeu_radicals/README.md](file:///Users/Larry/Projects/pnnh/babel/dicts/gwoyeu_radicals/README.md) 与真实 `dicts/gwoyeu_8105.dict.yaml` 码表：
  - 纯国罗 9,474 条音节全部仅以 13 个字母收尾：`{a, e, g, h, i, l, n, o, q, r, u, w, y}`；
  - 康熙 214 部首后缀与末形消歧码全部仅以另 13 个辅音字母开头：`{b, c, d, f, j, k, m, p, s, t, v, x, z}`；
  - **两集合交集为 `∅`**，且带后缀单字编码撞上任意其他纯国罗音节数为 **`0`**。
- **架构选择**：保持 `PinyinTrie` 只索引纯国罗音码（`gwoyeu_8105` + `gwoyeu_top100k`），新增独立轻量辅助映射 `GwoyeuRadicalTable`。当纯国罗精确命中为空且输入词元尾部 `1..4` 位以 `{b, c, d, f, j, k, m, p, s, t, v, x, z}` 起始时，切片尝试 `queryExactFullPinyin(purePrefix)` 并以尾部字母按形码前缀实时过滤末字后缀；**零新增 `PinyinTrie` 节点内存、零破坏渐进前缀补全配额**。
- **流式输入分析**：虽然形码首字母与纯国罗音节**尾字母**不交集（词尾切换完备无歧义），但形码首字母（13 个）与纯国罗音节**声母首字母**（22 个）存在 10 个字母交集（`b c d f j k m p s t`）。因此：
  1. 在编辑连写过程刚键入下一字声母的瞬态（如 `jehge` 后接 `s`），若 `s` 匹配末字形码则会短暂显示形码筛选候选；继续键入韵母后由于不再满足 `purePrefix`（`s` 后的串超过 4 位或首音节后缀规则脱离）并进入纯音码前缀/DP，会平滑切回多字连打；
  2. 严格遵循规格：仅支持词尾（单字尾或词组末字尾）形码过滤，不在多字词内部音节间插入形码，形码前缀匹配长度为 `1..4`。

---

## 3. 形码精准匹配 vs 前缀提前停分层的语义边界

- **冲突示例**：在现行 `gwoyeu_radicals_8105` 中，存在“短后缀是长后缀前缀”的同音字，例如：
  - `哎` (`ai`, 后缀 `k`) vs `唉` (`ai`, 后缀 `kf`)；
  - `艾` (`ay`, 后缀 `c`) vs `爱` (`ay`, 后缀 `clt`)；
  - `埃` (`ai`, 后缀 `t`) vs `癌`/`呆` 等多字延伸。
- **规则设计**：按 `typedSuffix` 对纯音码精确命中的候选做精确过滤时区分两层：
  1. **精确形码命中（`ExactSuffix`）**：`entrySuffix == typedSuffix`；
  2. **前缀延伸命中（`PrefixSuffix`）**：`entrySuffix.size() > typedSuffix.size()` 且 `entrySuffix.starts_with(typedSuffix)`。
- **排序与唯一直出规则**：
  - 展示排序：`ExactSuffix`（按词频降序）置前，紧随 `PrefixSuffix`（按词频降序）；同字多形不重复展示；
  - **唯一自动直出判定**：
    - 当 `exactSuffixCount == 1` 且（`prefixSuffixCount == 0` **或** 允许用户确认的短后缀精确截断：例如用户输入 `ayc ` 时，`ExactSuffix` 唯一为 `艾`，而 `爱` 是 `ayclt`，按 `ExactSuffix` 严格精确匹配已唯一指向 `艾`！）——WAIT 关键核查：`ayc` 如果输入者想要 `爱(ayclt)` 只打了第 1 位 `c`，此时 `艾(c)` 和 `爱(clt)` 同时出现在候选列表里，若用户看到候选有 `1. ayc 艾`、`2. ayclt 爱` 后敲空格就直出 `艾`，就相当于“短形码优先精确直出，想选长的再按 `l` 即 `aycl` 只剩 `爱` 时早停直出”；
    - 更审慎地核查：`8105` 同音字内是否存在大量短形码与长形码同音冲突？
      - 若同音内有 `艾(c)` 与 `爱(clt)`，用户打 `ayc` 候选列出 `[ayc 艾, ayclt 爱]`。若此时允许 `ayc ` 直接自动直出 `艾`，优势是打 `艾`（`ayc`）无需额外字母即可空格直出，打 `爱` 多按 1 个 `l`（`aycl`）即唯一直出 `爱`；反之如果因为存在 `爱(clt)` 而禁止 `ayc ` 直出，那么 `艾(c)` 将永远无法通过任何更多按键实现唯一直出（因为 `c` 已经是它的全部后缀，再无更多字母可按！）。
    - **结论**：当 `exactSuffixMatches.size() == 1` 时，`ExactSuffix` 唯一指代该词/字（且若不放行则该全后缀字永远失去直出能力），故“唯一 `ExactSuffix`”**OR**“`exactSuffixMatches.empty()` 且 `prefixSuffixMatches.size() == 1`（早停唯一）”均可触发唯一自动直出！（当然需满足无全拼/英文异字冲突、无跨拆分二义性）。

---

## 4. `gwoyeu_radicals.tsv` 多音字后缀与原生唯一字兜底机制

- 实测分析表明：
  1. 8105 单字中有 `243` 个汉字因多音字各自同音组重码状况不同而具有不止 1 个非空消歧后缀（如 `唉`：`ai -> kf`、`ay -> k`；`艾`：`ay -> c`、`yih -> ct`）；
  2. 原 `gwoyeu_radicals_8105.dict.yaml` 中有 `200` 条原生无重码读音（如 `fiaw` `覅`、`toen` `氽`）在单字表里后缀为空；但如果它们落在多字重码词的**末字**位置，词尾仍可能需要补末字部首区分。
- **方案**：在 `dicts/scripts/export_bundled_dicts.py` 导出 `schemes/gwoyeu_radicals.tsv`（三列 TSV：`汉字\t纯国罗音码\t形码后缀`）时：
  - 先按 `(汉字, 纯音码)` 写入来自 `gwoyeu_radicals_8105.dict.yaml` 与 `gwoyeu_8105.dict.yaml` 对齐后的精确非空消歧后缀；
  - 对 `200` 条原生唯一字读音以及通用兜底行（`pureReading = "*"`），从 `dicts/gwoyeu_radicals/data/{char_kangxi_radical,kangxi_214_suffixes}.tsv` 读取该字所属康熙 214 部首标准助记前缀作为默认兜底后缀：
    - **单字纯音码自带唯一性保真**：当单个汉字（只有 1 个字）在 `m_gwoyeuTrie` 查出为 `200` 个原生唯一音节时（未键入形码时已唯一直出），单字提示展示该字纯音码；同时在 `GwoyeuRadicalTable::lookupSuffix(lastChar, reading)` 中：
      - `(char, reading)` 精确存在非空后缀 -> 返回该后缀；
      - 否则取 `pureCode.ends_with(reading)` 最长音节命中或 `reading = "*"` 兜底部首（使带轻声词如 `那么`/`朋友` 的末字及 200 原生唯一字作词尾时照样有部首后缀可过滤）。

---

## 5. 跨方案阻断（`Q2 = A`）、DP 行为调整与受影响模块/测试审计

1. **保守跨方案阻断（`Q2 = A`）与 DP 自动直出边界变化**：
   - `FastCorrector.cpp` 维持 `!m_commonEnglishWords.contains(lowerToken) && hasAuxExactHit && allChineseExactSurfaces.size() == 1u`；
   - 因此同时开启全拼与国罗时，`jintian` 因全拼同时命中异字同音词，使 `allChineseExactSurfaces.size() > 1`，自动阻断直出；仅关闭全拼（纯国罗主力模式）或全拼无异字时正常直出；
   - 未登录纯国罗多字 DP 切分（`UnspacedDpSegmenter` 在纯国罗 `m_gwoyeuTrie` 上运行）：因纯国罗音节存在同音多字，按 `020 spec.md FR-005` 仅返回 Top 1–3 条 `DpGwoyeuSegment` 供手动选词，**不再置 `hasAuxExactHit = true`**（即纯国罗 DP 绝不自动直出；若需词尾形码消歧则通过用户按 `1/2/3` 选词或空格拆打实现）。
   - 同时保留当 `prefixSplit`（`m_gwoyeuTrie.queryPrefixSplit`）仅对纯音码前缀展开，避免任何形码组合爆炸。

2. **随包文件清单与版本哨兵升级**：
   - `DictionaryPaths::kBundledDictionaryVersion` 由 `"rime-frost-1.0.6-compact-100k"` 升级为 `"rime-frost-1.0.6-gwoyeu-aux-100k"`；
   - `schemes/` 下国罗资产替换为：
     - `schemes/gwoyeu_8105.dict.yaml`（9,474 条，拷贝自 `dicts/gwoyeu_8105.dict.yaml`）
     - `schemes/gwoyeu_top100k.dict.yaml`（100,000 条，从 `dicts/gwoyeu_base.dict.yaml` + `dicts/gwoyeu_ext.dict.yaml` 去重合并并按统一 7 亿语料权重取 Top 100,000 词）
     - `schemes/gwoyeu_radicals.tsv`（~9,474 条音形映射 + 单字 `*` 默认部首兜底）
   - `babel/main.cpp` 在覆盖部署新资产时同步清理旧版遗留的 `schemes/gwoyeu_radicals_8105.dict.yaml` 与 `schemes/gwoyeu_radicals_top30k.dict.yaml`；
   - `babel/CMakeLists.txt`、`babel/src/fastpath/RimeDictLoader.cpp`（`needsBundledDictionarySync`）、`babel/content/dictionaries/NOTICE-rime-frost.txt` 及 `babel/content/SettingsPanel.qml:265` 文案（`"国语罗马字 + 形码辅助（8105单字 + Top 10万词）"`）同步更新。

3. **受影响测试全量审计**：
   - `tests/fastpath/RimeDictLoaderTest.cpp`：原检查旧 `gwoyeu_radicals_*` 文件清单的测试更新为新 3 文件清单 `schemes/gwoyeu_8105.dict.yaml`、`schemes/gwoyeu_top100k.dict.yaml`、`schemes/gwoyeu_radicals.tsv`；
   - `tests/fastpath/FastCorrectorTest.cpp`：更新 `019` 的 `DpSegmentationProtectsEnglishAndAutoResolvesOnlyUniqueGwoyeuWithBackspaceRevert` 中依赖旧“全字部首 DP 直出”的断言，改为验证新版“纯国罗静态无重码词直接直出 + 重码单字/词组词尾形码按需过滤直出 + 未登录纯国罗 DP 仅手动选词绝不直出 + 退格恢复原字母 + `Q2 = A` 全阴平双开全拼阻断直出”；
   - `tests/fastpath/FastCorrectorRealDictionaryPerformanceTest.cpp`：更新校验 `schemes/` 新 3 文件与 Top 10 万纯国罗词条数，增补真实 10 万国罗词汇原生直出率（`>= 93%`）、词尾形码实时消歧（`< 2 ms`）与未登录纯国罗长串 DP（`< 8 ms`）验证；
   - 新增 `tests/fastpath/GwoyeuRadicalTableTest.cpp`（自动发现）：验证 `gwoyeu_radicals.tsv` 解析、多音字同字异形（如 `唉/ai->kf` vs `唉/ay->k`）、末字 UTF-8 提取、`*` 兜底与 `isRadicalStartChar` 边界。
