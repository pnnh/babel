# 接口与行为契约：`020-gwoyeu-auxiliary-radical`

**Branch**: `020-gwoyeu-auxiliary-radical` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/020-gwoyeu-auxiliary-radical/spec.md)

---

## 一、`GwoyeuRadicalTable` 查表与末字后缀解析契约

1. **文件解析（`parseContent` / `loadFromFile`）**：
   - 按行解析 UTF-8 文本，忽略空行与 `#` 开头注释行；
   - 每条有效行按制表符分割为 3 列：`surfaceChar \t readingKey \t suffix`；
   - 若 `readingKey == "*"`，写入默认字形映射 `m_defaultSuffixes[surfaceChar] = suffix`；否则写入精确定位映射 `m_readingSuffixes[surfaceChar + '\t' + readingKey] = suffix`，同时若 `m_defaultSuffixes` 中尚无该字且 `!suffix.empty()`，记录首个非空后缀作兜底。
2. **后缀查找（`lookupSuffix(surfaceForm, pureCode)`）**：
   - 提取 `surfaceForm` 最后一个 UTF-8 码点 `lastChar`；
   - 在 `m_readingSuffixes` 中尝试匹配 `(lastChar, suf)`，规则为：若 `pureCode.size() >= reading.size()` 且 `pureCode.ends_with(reading)`，取**命中长度最大**的 `reading` 对应 `suffix`；
   - 若未命中精确读音（如轻声或变调差异）或匹配结果为空串，回退查询 `m_defaultSuffixes[lastChar]`。
3. **正交辅音集合（`isRadicalStartChar`）**：
   - 仅对 `{b, c, d, f, j, k, m, p, s, t, v, x, z}` 返回 `true`；对纯国罗收尾字母集 `{a, e, g, h, i, l, n, o, q, r, u, w, y}` 恒返回 `false`。

---

## 二、`FastCorrector` 国罗四阶段检索与词尾形码过滤契约

当 `m_options.enableGwoyeuRadicals == true` 且处理纯 ASCII 小写词元 `lowerToken` 时，按下列严格优先级与流控执行：

1. **阶段 1 — 纯音码精确命中（`m_gwoyeuTrie.queryExactFullPinyin(lowerToken)`）**：
   - 若命中非空：
     - 将所有命中的 `surfaceForm` 插入 `allChineseExactSurfaces`，并置 `hasAuxExactHit = true`；
     - 单字候选：查询 `suf = m_gwoyeuRadicals.lookupSuffix(match.surfaceForm, lowerToken)`，若 `!suf.empty()` 且为该单字补充了完整可输入形码，`displayText = lowerToken + suf + " " + match.surfaceForm`，否则 `displayText = lowerToken + " " + match.surfaceForm`；
     - 多字词候选：`displayText = lowerToken + " " + match.surfaceForm`（无须展示形码，仅重码时可尾随补码）。
2. **阶段 2 — 词尾按需形码过滤（仅当阶段 1 精确命中为空、且 `!m_gwoyeuRadicals.empty()`、`lowerToken.size() >= 2` 时执行）**：
   - 定义最大后缀宽度 `kMaxRadicalSuffixLen = 4`；
   - 按 `suffixLen = 1 .. std::min<std::size_t>(kMaxRadicalSuffixLen, lowerToken.size() - 1)` 递增扫描：
     - 切分 `typedSuffix = lowerToken.substr(lowerToken.size() - suffixLen)`；
     - 若 `!GwoyeuRadicalTable::isRadicalStartChar(typedSuffix[0])`，跳过该长度（保证只有合法形码辅音起始才会反推纯音码，杜绝误拆纯音音节）；
     - 切分 `purePrefix = lowerToken.substr(0, lowerToken.size() - suffixLen)`；
     - 若 `!m_gwoyeuTrie.queryExactFullPinyin(purePrefix, kTopKCandidates)` 非空，分别考察每个候选 `match` 的末字后缀 `fullSuffix = m_gwoyeuRadicals.lookupSuffix(match.surfaceForm, purePrefix)`：
       - 若 `fullSuffix == typedSuffix` -> 收入 `exactSuffixChars/Words`；
       - 否则若 `fullSuffix.size() > typedSuffix.size()` 且 `fullSuffix.starts_with(typedSuffix)` -> 收入 `prefixSuffixChars/Words`。
   - **收敛与唯一直出判定**：
     - 只要累计收集到任意 `ExactSuffix` 或 `PrefixSuffix` 匹配即停止继续无谓增长；
     - `hasGwoyeuTailFilterHit = true`；展示顺序：`ExactSuffix`（单字→词组）优先于 `PrefixSuffix`（单字→词组），`displayText = purePrefix + fullSuffix + " " + match.surfaceForm`；
     - **直出唯一判定**：
       - 计算过滤后的去重集合：若 `exactSuffixSurfaces.size() == 1u`（短全后缀精确唯一，如 `艾/c` vs `爱/clt` 下输入 `ayc`）**OR**（`exactSuffixSurfaces.empty() && prefixSuffixSurfaces.size() == 1u`，早停唯一，如 `aycl` 只剩 `爱`），则仅将该唯一决定表面写入 `allChineseExactSurfaces` 并置 `hasAuxExactHit = true`；
       - 否则（存在 `>= 2` 个同形码异字竞争），将该组全部过滤表面写入 `allChineseExactSurfaces`（必然使 `allChineseExactSurfaces.size() >= 2u`，阻断直出，保留手动选词与继续补码能力）。
3. **阶段 3 — 未登录纯国罗多字 DP 切分（仅当阶段 1 与阶段 2 均无命中时执行）**：
   - 调用 `UnspacedDpSegmenter::segment(m_gwoyeuTrie, lowerToken, UnspacedDpSegmenter::kMaxGwoyeuInputLength, 3)`；
   - 输出至 `DpGwoyeuSegment`（`displayText = spacedMatchedCode + " " + surfaceForm`）；
   - 将所有 DP 候选 `surfaceForm` 写入 `allChineseExactSurfaces`（跨方案冲突统计），**MUST NOT 置 `hasAuxExactHit = true`**（遵守 `020 FR-005`：未登录纯国罗 DP 永不自动直出）。
4. **阶段 4 — 纯音码渐进前缀展开（仅光标所在编辑词元且长度 >= 2 时执行）**：
   - 仅检索 `m_gwoyeuTrie.queryPrefixSplit(lowerToken, ...)`，不展开形码组合，保持首页跨类 3 槽位配额。

---

## 三、英文保护与双开保守跨方案阻断契约（`Q2 = A`）

- 维持精确分层优先秩序：`ExactEnglish > ExactGwoyeuChar/Word > ExactPinyinChar/Word > ExactXiaoheChar/Word > DpGwoyeuSegment > DpPinyinSegment > Prefix...`；
- 对所有命中 `m_commonEnglishWords.contains(lowerToken)` 的单词（涵括与纯国罗 152 个单字码或 60 个词组码重名的全部英文词），`ExactEnglish` 恒居首位且禁止任何自动直出；
- 同时开启全拼与纯国罗时，只要全拼在 `allChineseExactSurfaces` 中引入任一异字候选（含约 `2.33%–2.51%` 的全阴平重码词如 `jintian`），`allChineseExactSurfaces.size() >= 2u`，保守阻断自动直出。
