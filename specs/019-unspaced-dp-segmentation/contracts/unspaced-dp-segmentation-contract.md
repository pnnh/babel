# 接口与行为契约：`019-unspaced-dp-segmentation`

**Branch**: `019-unspaced-dp-segmentation` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/019-unspaced-dp-segmentation/spec.md)

---

## 一、`PinyinTrie::findPrefixEdges` 契约

- 函数签名：
  ```cpp
  std::vector<PrefixEdge> findPrefixEdges(std::string_view text,
                                          std::size_t startPos,
                                          std::size_t maxPerEdgeChars = 3,
                                          std::size_t maxPerEdgeWords = 3) const;
  ```
- 契约保证：
  1. `startPos >= text.size()` 或 `m_fullRoot` 为空时返回空；
  2. 仅沿着 `text[startPos..]` 单遍遍历 `m_fullRoot`，不拷贝子串；
  3. 仅返回 `endPos > startPos` 且 `chars` 或 `words` 非空的边；每边按词频降序截断为至多 `maxPerEdgeWords` 与 `maxPerEdgeChars` 项，不改动 `queryByFullPinyin` / `queryPrefixSplit` / `queryExactFullPinyin` 既有语义。

---

## 二、`UnspacedDpSegmenter` 切分与去重唯一性契约

- 函数签名：
  ```cpp
  static SegmentResult segment(const PinyinTrie &trie,
                               std::string_view lowerToken,
                               std::size_t maxInputLength,
                               std::size_t maxResults = kDefaultMaxResults);
  ```
- 契约保证：
  1. **长度门禁**：`lowerToken.size() < 2` 或 `lowerToken.size() > maxInputLength`（全拼 `96`、国罗 `160`）直接 `O(1)` 返回空结果（`candidates.empty()`，`hasMultipleDistinctSurfaces = false`）。
  2. **100% 首尾全覆盖与最小分段**：每条有效输出路径 MUST 恰好从下标 `0` 覆盖至 `lowerToken.size()` 且由至少 `2` 段非空边拼接而成；任意残缺或中途无出边字符串返回空，**绝不返回部分前缀截断结果**。
  3. **排序与表面去重**：按 $\sum (\ln(w_k + 1) - 20.0)$ 降序选择大词块优先、词块更少、词频更高的最优路径；对结果按拼接后完整 `surfaceForm` 去重（保留得分最高路径的 `spacedMatchedCode`），最多返回 `maxResults`（默认 `3`）条。
  4. **唯一性标志**：`hasMultipleDistinctSurfaces` 仅反映到达下标 `lowerToken.size()`（`segmentCount >= 2`）且按 `surfaceForm` 去重后是否存在 `>= 2` 个不同目标汉字串（同汉字串的不同拆法合并后计作 1 种表面）。

---

## 三、`FastCorrector` 排序、英文保护与自动直出契约

1. **方案范围约束**：
   - `enableGwoyeuRadicals == true` 且静态国罗无精确命中时，对 `lowerToken` 调用 `segment(m_gwoyeuTrie, lowerToken, kMaxGwoyeuInputLength, 3)`；
   - `enablePinyin == true` 且静态全拼无精确命中时，对 `lowerToken` 调用 `segment(m_trie, lowerToken, kMaxPinyinInputLength, 3)`；
   - **小鹤音形**（`m_xiaoheTrie`）MUST NOT 调用 `UnspacedDpSegmenter`。
2. **候选分层顺序**：
   - 精确层：`ExactEnglish > ExactGwoyeuChar/Word > ExactPinyinChar/Word > ExactXiaoheChar/Word`；
   - 动态切分层：`DpGwoyeuSegment` → `DpPinyinSegment`；
   - 渐进前缀层：`PrefixEnglish > PrefixGwoyeu* > PrefixPinyin* > PrefixXiaohe*`；
   - 延续 `seenSurfaces` 去重；对命中 `ExactEnglish` 的英文单词（如 `hello`、`good`），即使静态无中文命中而 DP 偶发可切出汉语片段，精确英文仍居首位且策略 A 保持英文原样。
3. **分隔符零歧义自动直出联动（`FR-007`）**：
   - 当静态中文命中尚未判定且国罗 DP 生效并产生唯一去重输出（`!dpGwoyeu.candidates.empty()`）时：
     - 将 `dpGwoyeu` 所有候选 `surfaceForm` 写入 `allChineseExactSurfaces`，并置 `hasAuxExactHit = true`；
     - 若全拼 DP 亦产生候选，同样将其候选 `surfaceForm` 写入 `allChineseExactSurfaces`（参与跨方案异字冲突阻断），但**绝不置 `hasAuxExactHit = true`**。
   - 最终满足 `allowAutoResolve && autoResolveUnambiguous && (enableGwoyeuRadicals || enableXiaohe) && !m_commonEnglishWords.contains(lowerToken) && hasAuxExactHit && allChineseExactSurfaces.size() == 1u` 时写入 `cell.autoResolvedSurface`；退格返回该词元或未敲分隔符时自动清零还原。

---

## 四、不变边界（Out of Scope）

- `babel/content/dictionaries/` 随包静表及 `schemes/` 条目数与内容保持 `018` 基线零改动；
- `dicts/` 全量码表与脚本零改动；
- `SessionController`、`SettingsPanel.qml`、`DictionaryPaths`、`DictionarySchema`、`RimeDictLoader`、`XiaoheEncoder`、`UserLexiconStore`、`StatisticalContextReranker`、`HybridContextReranker`、`slowpath/`、`ipc/`、`macos/` 均保持零改动。
