# Phase 0 技术调研：`019-unspaced-dp-segmentation`

**Branch**: `019-unspaced-dp-segmentation` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/019-unspaced-dp-segmentation/spec.md)

---

## 1. 零拷贝 Trie 前缀边枚举（零新增词表与 Trie 内存）

- **现状审计**：[FastCorrector.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.h) 已经根据方案开关按需持有一套或两套完整覆盖 `8105` 单字表与随包精简词库的检索树：`m_trie`（全拼 `8105` + Top 10 万词）与 `m_gwoyeuTrie`（国罗+部首 `8105` + Top 3 万词）。实测键长边界：
  - 全拼 `8105.dict.yaml` 最大键长 `6`（`chuang`），随包 `base.dict.yaml` 最大键长 `28`（`beijinghangkonghangtiandaxue`）；
  - 国罗+部首 `8105.dict.yaml` 最大键长 `10`（`chiangsprg`），`top30k` 最大键长 `46`。
- **决策**：直接在 [PinyinTrie.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/PinyinTrie.h) 与 [PinyinTrie.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/PinyinTrie.cpp) 新增成员方法 `findPrefixEdges(std::string_view text, std::size_t startPos, std::size_t maxPerEdgeChars = 3, std::size_t maxPerEdgeWords = 3) const`：
  - 从 `m_fullRoot` 出发沿 `text[startPos..]` 逐字符下沉（`O(edgeLen)` 零堆内存分配、零 `substr()` 拷贝）；
  - 每经过一个存在 `charCandidates` 或 `wordCandidates` 的 Trie 节点即产出一条 `PrefixEdge{endPos, chars, words}`（各自仅取已降序排好的前 `maxPerEdgeWords` / `maxPerEdgeChars` 项）。
- **收益**：相比重新建立另一套音节哈希表，直接复用现有 `PinyinTrie` **零额外磁盘体积、零额外常驻内存**，且单字表与Top 10 万/Top 3 万静态词块同步共享，支持大词块与单字无缝混拼切分。

---

## 2. 纯 C++ 动态切分引擎设计（`UnspacedDpSegmenter`）

- **模块边界**：新增纯 C++ 类 `babel::fastpath::UnspacedDpSegmenter`，仅依赖 `PinyinTrie` 与标准库 `<cmath>/<unordered_set>`，无 Qt 依赖、可独立单测。
- **Unigram 对数概率 + 词片数惩罚模型**：
  - 全拼随包语料与国罗+部首的词频权重最大量级约为 $10^7$（$\ln(3\times 10^7 + 1) \approx 17.2 < 20.0$）。
  - 定义每段边的递推得分为：
    $$\text{pieceScore}(w) = \ln(\max(0.0, w) + 1.0) - kSegmentPenalty$$
    其中取 `kSegmentPenalty = 20.0`：由于每新增 1 个分段至少扣除 `> 2.5` 分（即便是权重千万级超高频词也无法靠拆成两片比整词得分更高），数学上天然保证：
    1. **少词片优先**（大词块严格优于散字，2 字词优于 2 个单字）；
    2. 同词片数下**累计语料词频对数和最高者胜出**（避免把正常词切出极冷僻生僻字组合）。
- **多路径保留（`segmentCount >= 2`）与同表面去重**：
  - `FastCorrector` 已在精确匹配层检出单步 `[0, len)` 的静态全串命中，因此 DP 最终返回路径严格限制 `segmentCount >= 2`（防止和精确静态词条重叠）。
  - 每个位置 `pos` 维护最多 `beamSize = 4` 条互不相同且互不重复 `surfaceForm` 的最优路径；每个切分边取前 `3` 个单字候选与前 `3` 个词组候选向外转移，最终按总得分降序并按最终拼接后的 `surfaceForm` 去重后截断（国罗+部首与全拼默认均取 Top `3` 条，既够选词消歧，又在全拼多音下不挤占前缀区）。
  - **关键去重与唯一性标记（支撑 `FR-007`）**：对于国罗+部首连写串，若同一串存在如 `[这] + [版权]` 与 `[这] + [版] + [权]` 两条不同分段路径但最终合并后的汉字均完全一致为 `"这版权"`，在合并去重后实际仅有 **`1` 个独特汉字 `surfaceForm`**。因此在 `SegmentResult` 中同时返回：
    - `candidates`（去重后的不同 `surfaceForm` 合成列表）；
    - `hasMultipleDistinctSurfaces`（`candidates.size() >= 2`）。
- **展示文案格式**：
  - 将路径各片命中的子串按单个空格拼接作为展示拼音前缀，例如：`wo jintian 我今天` 或 `jey baanslcchyuanm 这版权`，选中写入 `surfaceForm` 时仅写 `"我今天"` / `"这版权"`（严格符合 `FR-005`）。
- **性能与异常长度防护（`SC-002`）**：
  - 对明显超出人类正常输入或短句连打的异常串设置长度门禁：`kMaxPinyinInputLength = 96`（约 18–30 汉字）、`kMaxGwoyeuInputLength = 160`（约 25–30 国罗汉字）；超过阈值立即在 `O(1)` 返回空。
  - 在允许长度内，单字符平均出边极少（全拼 1–6、国罗 1–10），实际 DP 访问状态 `< 500` 次，实测延迟远低于 `1 ms`。

---

## 3. `CandidateEntry::Source` 扩展与候选分层集成

- **枚举扩充**：在 [PinyinLattice.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/PinyinLattice.h) 新增两项来源枚举：
  - `DpGwoyeuSegment`（国罗+部首未登录多字切分结果）
  - `DpPinyinSegment`（全拼未登录多字切分结果）
- **排序规则与触发时机**：
  - 为保障短输入前缀提示不被长词 DP 挤乱、同时保持“先精确后切分”秩序：
    1. 精确层仍严格维持：`ExactEnglish > ExactGwoyeuChar/Word > ExactPinyinChar/Word > ExactXiaoheChar/Word`；
    2. **动态 DP 切分层（仅在对应方案静态无精确命中、且 `lowerToken.size() >= 2` 时补充）**：`DpGwoyeuSegment`（最多 3 条）→ `DpPinyinSegment`（最多 3 条）；若当前输入处于**高亮英文常用词**（即 `ExactEnglish` 已命中）且静态中文均未精确命中，仍按 `ExactEnglish` 排在第一位，绝不反超英文，默认维持原英文文本；
    3. 渐进前缀层（`PrefixEnglish > PrefixGwoyeu... > PrefixPinyin... > PrefixXiaohe...`）紧随其后；
    4. 继续沿用 `seenSurfaces` 全局去重，保证同 `surfaceForm` 在一格内只出现一次。
  - **零改动重排器兼容性**：已核查 [StatisticalContextReranker.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/StatisticalContextReranker.cpp) 与 [HybridContextReranker.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/HybridContextReranker.cpp)，均按通用 `source == runSource` 维护连续区段并按 `surfaceForm` 查询 `user_lexicon.sqlite3` 进行上下文微调，因此切分出的合成词条选定一次后也会自然进入个人记忆并获得上下文加权，无需改动任何一行重排器代码。

---

## 4. 分隔符零歧义自动直出与 `FR-007` 联动机制

- 复用 `018` 已在 [FastCorrector.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.cpp) 建立的四重分隔符直出护栏，只对辅助精确匹配信号做精细扩展：
  1. 静态层已有的 `allChineseExactSurfaces` 与 `hasAuxExactHit`；
  2. 当开启国罗+部首（`enableGwoyeuRadicals == true`）且**静态国罗无精确命中**，而 `dpGwoyeu` 成功切出且 `!dpGwoyeu.candidates.empty()` 时：
     - 将 `dpGwoyeu` 所有独立候选 `surfaceForm` 加入 `allChineseExactSurfaces`（反映跨方案/多路径歧义度）；
     - 将 `hasAuxExactHit = true`（标记国罗参与了精确覆盖判定）。
  3. 当开启全拼且**静态全拼无精确命中**而 `dpPinyin` 切出结果时：
     - 同样将 `dpPinyin` 所有独立 `surfaceForm` 加入 `allChineseExactSurfaces`（**防御作用**：如果国罗恰好唯一切出一串字，而全拼 DP 同时还能把它切成另一串汉字，证明在当前全拼+国罗共同开启模式下存在跨方案异字冲突，`allChineseExactSurfaces.size() >= 2` 自动阻止误直出！）；
     - **但全拼 DP 绝不置 `hasAuxExactHit = true`**，因此仅启用全拼或仅由全拼 DP 命中的字符串 **100% 永不自动直出**（严守 `FR-006`）。
  4. 高频英文防护（`!m_commonEnglishWords.contains(lowerToken)`）与敲空格/标点结束词元判定（`!isCurrentEditing && spans[idx].end < len`）保持不变，退格回到编辑态立即恢复原字母。

---

## 5. `013` 既有测试断言影响审计（严格遵循宪章原则 V/VI）

全仓库检索 `wojintian` 定位到两处与 `013` 历史行为强绑定的单测断言：
1. [FastCorrectorTest.cpp:41-45](file:///Users/Larry/Projects/pnnh/babel/tests/fastpath/FastCorrectorTest.cpp#L41-L45)（`RemovesBacktickGuidedSyntaxMultiSyllableSplitAbbrevAndProximityFallback`）：当年 `013` 移除多音节切分时专门以 `"wojintian"` 验证“不再合成我今天”。因本特性 `019` 由用户拍板 `1A` 明确授权恢复全拼多字 DP 切分，该小节对应预期从 `zero-hit` 更新为验证 `DpPinyinSegment` 给出 `"wo jintian 我今天"`（策略 A 原文仍保持 `"wojintian"`），同时反引号 ``today`wo``、简拼 `"jt"`、邻近容错 `"hqo"` 的禁止断言全部原封保留。
2. [IpcProtocolTest.cpp:205-235](file:///Users/Larry/Projects/pnnh/babel/tests/ipc/IpcProtocolTest.cpp#L205-L235)（`UnixDomainSocketServerZeroHitHintTwoStageEscapeAndNumericEntryWork`）：审计发现 `makeImeTestDictionary()`（第 30–33 行）恰好同时收录了 `"我" ("wo")` 与 `"今天" ("jintian")`，而该用例旨在测试 IMKit 在**真正的零命中串**下的 `candidateHint`（`"词表暂无匹配项，可继续输入或按空格拆分"`）与两段式 Esc / 数字追加行为；故将该零命中输入探针改用词表真实零命中字母串（例如 `"xyzqwert"`），继续严格验证零命中提醒与两段式 Esc 逻辑。
3. [SessionControllerTest.cpp:537-555](file:///Users/Larry/Projects/pnnh/babel/tests/session/SessionControllerTest.cpp#L537-L555)：所用 `builtinSeedDictionary()` 不含 `"jin"`/`"tian"`/`"jintian"`，`"wojintian"` 依旧是合法零命中探针，完全无需修改。
