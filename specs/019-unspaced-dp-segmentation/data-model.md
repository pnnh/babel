# 数据模型设计：`019-unspaced-dp-segmentation`

**Branch**: `019-unspaced-dp-segmentation` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/019-unspaced-dp-segmentation/spec.md)

---

## 1. Trie 前缀边视图模型（`PinyinTrie::PrefixEdge`）

新增于 [PinyinTrie.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/PinyinTrie.h)，供动态切分器零拷贝读取当前检索树从 `startPos` 出发的所有完整有效片：

| 字段 | 类型 | 说明 |
| :--- | :--- | :--- |
| `endPos` | `std::size_t` | 该有效前切片在输入串中的结束下标（满足 `endPos > startPos`） |
| `chars` | `std::vector<std::pair<std::string, double>>` | 该节点按词频降序排好的前 `maxPerEdgeChars` 个单字 `(surfaceForm, weight)` |
| `words` | `std::vector<std::pair<std::string, double>>` | 该节点按词频降序排好的前 `maxPerEdgeWords` 个多字词 `(surfaceForm, weight)` |

> 说明：完全复用现有 `m_fullRoot` 节点内存，不复制键字符串，不在运行时重建额外字典容器。

---

## 2. 动态切分输入与结果模型（`UnspacedDpSegmenter`）

新增纯 C++ 类 [babel/src/fastpath/UnspacedDpSegmenter.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/UnspacedDpSegmenter.h)：

### 2.1 切分合成候选 `SegmentCandidate`

| 字段 | 类型 | 说明 |
| :--- | :--- | :--- |
| `surfaceForm` | `std::string` | 拼接后的纯净汉字组合串（如 `"这版权"` 或 `"我今天"`） |
| `spacedMatchedCode` | `std::string` | 按切分片以空格拼接的可读编码提示（如 `"jey baanslcchyuanm"` 或 `"wo jintian"`） |
| `score` | `double` | Unigram 对数得分 $\sum_{k=1}^{m}(\ln(w_k + 1) - 20.0)$ |
| `minPieceWeight` | `double` | 组成该路径各片段中的最小原始权重（供展示与诊断参考） |
| `effectiveWeight` | `double` | 用于 `CandidateEntry::rawWeight` 的正权归一化标量 |
| `segmentCount` | `std::size_t` | 切分片段数量（约束 `segmentCount >= 2`） |

### 2.2 切分输出 `SegmentResult`

| 字段 | 类型 | 说明 |
| :--- | :--- | :--- |
| `candidates` | `std::vector<SegmentCandidate>` | 按 `score` 降序并按 `surfaceForm` 去重后的候选列表（上限 `maxResults`，默认 `3`） |
| `hasMultipleDistinctSurfaces` | `bool` | 当去重后的有效 `surfaceForm` 个数 `>= 2` 时为 `true`；为 `false` 且 `candidates.size() == 1` 时代表唯一汉字路径 |

### 2.3 DP 边界与约束常量

| 常量 | 取值 | 作用 |
| :--- | :--- | :--- |
| `kSegmentPenalty` | `20.0` | 单片切分惩罚项，数学上确保大词块恒优于拆散单字 |
| `kBeamWidth` | `4` | 每个 DP 位置保留的最优去重路径数 |
| `kDefaultMaxResults` | `3` | 单方案在同格位注入候选框的最大合成条目数 |
| `kMaxPinyinInputLength` | `96` | 全拼连写防卡顿最大字符长度 |
| `kMaxGwoyeuInputLength` | `160` | 国罗+部首连写防卡顿最大字符长度 |

---

## 3. 候选来源枚举增量（`CandidateEntry::Source`）

位于 [PinyinLattice.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/PinyinLattice.h)，在精确层之后、渐进前缀层之前新增两项：

| 枚举值 | 排序层位 | 展示文案格式 | 是否允许接入零歧义直出 |
| :--- | :--- | :--- | :--- |
| `DpGwoyeuSegment` | 紧随所有精确层之后、在全拼 DP 与全部前缀层之前 | `"<切分国罗序列> <目标汉字>"` | **允许**（仅当静态国罗无精确命中、非英文、无跨方案冲突且唯一输出汉字时） |
| `DpPinyinSegment` | 紧随 `DpGwoyeuSegment`（或精确层）之后、在全部前缀层之前 | `"<切分拼音序列> <目标汉字>"` | **禁止**（永远仅限候选手动消歧，仅用于提供跨方案冲突拦截信息） |

---

## 4. 随包词库与配置数据模型零变更边界

- `babel/content/dictionaries/`（`8105` + Top 10 万 `base/ext`）与 `babel/content/dictionaries/schemes/`（`xiaohe_shapes.tsv`、`gwoyeu_radicals_8105`、`gwoyeu_radicals_top30k`）**零改动**；
- `dictionary.sqlite3`、`user_lexicon.sqlite3` 与 `QSettings` inputs/settings 键值结构**零改动**。
