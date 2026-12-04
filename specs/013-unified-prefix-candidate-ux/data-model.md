# 数据模型变更：`013-unified-prefix-candidate-ux`

**Branch**: `013-unified-prefix-candidate-ux` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/013-unified-prefix-candidate-ux/spec.md)

本文档定义由 [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/013-unified-prefix-candidate-ux/spec.md) 引入的核心实体结构变更、校验规则、不变式及状态转换。

---

## 1. `babel::fastpath::PinyinTrie` 与 `TrieMatch`

### 1.1 字段增删

| 成员 / 方法 | 变更类型 | 变更前 | 变更后 | 说明 |
|-------------|----------|--------|--------|------|
| `TrieMatch::matchedPinyin` | **新增** | 无 | `std::string matchedPinyin` | 命中的完整拼音串，用于拼接 `<完整拼音> <目标汉字>` 展示文案 |
| `TrieMatch::{surfaceForm, weight, exactLengthMatch}` | **保留** | 同前 | 同前 | `exactLengthMatch == true` 表示精确命中（溢出深度为 0） |
| `kDefaultPrefixOverreach` | **新增** | `kMaxFullPinyinPrefixOverreach = 1`, `kMaxPrefixPredictionOverreach = 3` | `static constexpr std::size_t kDefaultPrefixOverreach = 6` | 全拼渐进前缀统一最大溢出长度 |
| `m_abbrevRoot` | **删除** | `std::unique_ptr<TrieNode> m_abbrevRoot` | 删除 | 彻底取消简拼 Trie 索引 |
| `queryByAbbrev()`, `queryExactAbbrev()` | **删除** | 简拼查询方法 | 删除 | 不再提供任何简拼检索接口 |

### 1.2 校验规则

- 当 `maxOverreach == 0`（精确匹配）时，`matchedPinyin` 恒等于输入查询串（小写），`exactLengthMatch == true`。
- 当 `maxOverreach > 0`（前缀匹配）时，`collectCandidates()` 在递归下探过程中维护路径前缀后缀并校验 `matchedPinyin.size() <= prefix.size() + maxOverreach`。

---

## 2. `babel::fastpath::EnglishWordList`

### 2.1 接口变更

| 成员 / 方法 | 变更类型 | 签名 / 值 | 说明 |
|-------------|----------|-----------|------|
| `kDefaultMaxPrefixOverreach` | **新增** | `static constexpr std::size_t kDefaultMaxPrefixOverreach = 6` | 英文渐进前缀默认最大溢出深度 |
| `queryByPrefix()` | **扩展** | `queryByPrefix(const std::string &prefix, std::size_t maxResults = 9, std::size_t maxOverreach = kDefaultMaxPrefixOverreach) const` | 仅收集 `word.size() <= prefix.size() + maxOverreach` 的单词 |

### 2.2 校验规则

- 通过限深遍历收集 `depthBelowPrefix <= maxOverreach` 的所有终止节点词频下标并按词频（升序下标，越靠前词频越高）排序后截断至 `maxResults`，避免 `topIndices` 缓存中夹杂超长词汇挤掉合规高频词。

---

## 3. `babel::fastpath::FastCorrectorOptions`

| 字段 | 变更类型 | 说明 |
|------|----------|------|
| `enableProximityFallback` | **删除** | 彻底移除邻近键位容错路径及其配置项 |
| `enableEnglishCandidates` | **保留** | 默认 `true` |
| `maxPrefixOverreach` | **新增** | `std::size_t maxPrefixOverreach = 6`；当输入词元长度 `>= 2` 时，英文前缀与拼音前缀均受此最大溢出长度约束 |

---

## 4. `babel::fastpath::CandidateEntry`

### 4.1 `Source` 枚举（方案 B 六层 + 非字母透传）

```cpp
enum class Source {
  ExactEnglish,      ///< 1. 精确匹配英文单词
  ExactPinyinChar,   ///< 2. 精确匹配拼音单字（1 个 Unicode 码点）
  ExactPinyinWord,   ///< 3. 精确匹配拼音词组（>= 2 个 Unicode 码点）
  PrefixEnglish,     ///< 4. 渐进英文前缀（len <= input + maxOverreach）
  PrefixPinyinChar,  ///< 5. 渐进拼音单字前缀（len <= input + maxOverreach）
  PrefixPinyinWord,  ///< 6. 渐进拼音词组前缀（len <= input + maxOverreach）
  Passthrough,       ///< 非字母词元（数字、标点、既有中文等）原样透传
};
```

> 移除：`FullPinyinTrie`、`AbbrevTrie`、`EditDistanceFallback`、`EnglishWordListPassthrough`、`EnglishPrefixTrie`。

### 4.2 字段变更与展示/写入分离

| 字段 | 变更类型 | 含义与约束 |
|------|----------|------------|
| `surfaceForm` | **保留** | 选中后写入/替换到文本中的纯净目标词形（英文词或纯汉字，如 `"hello"`、`"黑"`、`"和气"`） |
| `displayText` | **新增** | 候选栏面向用户的展示文案：英文类与 `Passthrough` 等于 `surfaceForm`；所有拼音类（第 2/3/5/6 层）为 `<matchedPinyin> <surfaceForm>`（如 `"hei 黑"`、`"heqi 和气"`） |
| `rawWeight` | **保留** | 来源原始词频权重 |
| `normalizedWeight` | **保留** | 同格位内归一化权重 |
| `source` | **更新** | 上述 7 个新枚举值之一 |
| `latinOriginLengthMismatch` | **删除** | 策略 A 下已无自动替换与风险坍缩标注需求，彻底删除 |

---

## 5. `babel::fastpath::PinyinLatticeCell`

| 字段 | 变更类型 | 默认值 | 说明 |
|------|----------|--------|------|
| `isPinyinGuided` | **删除** | — | 已彻底移除反引号 `` ` `` 拼音引导状态 |
| `isZeroHitAlphabetic` | **新增** | `false` | 当且仅当 `originalToken` 为纯 ASCII 字母串且六层检索总命中数为 0 时置为 `true` |
| `candidates` | **保留** | `{}` | 统一候选条目列表（最多 90 项，方案 B 排序 + 首页配额） |
| `manualOverride` | **保留** | `""` | 用户按数字键 `1–9` 选定后记录的纯净目标文本（`surfaceForm`） |

### 5.1 格位不变式（Invariants）

1. **字母词元（命中 `>= 1` 条）**：`isZeroHitAlphabetic == false`；`candidates.size() >= 1 && <= 90`；所有条目的 `source` 属于方案 B 六层之一。
2. **字母词元（零命中）**：`isZeroHitAlphabetic == true`；`candidates.empty() == true`；`isAmbiguous() == false`。
3. **非字母词元（数字、标点（含 `` ` ``）、已有中文）**：`isZeroHitAlphabetic == false`；`candidates.size() == 1`；`candidates[0].source == Source::Passthrough`；`candidates[0].displayText == candidates[0].surfaceForm == originalToken`。
4. **策略 A 渲染不变式**：`PinyinLattice::toDisplayText()` 与 `PinyinLattice::toAnnotatedPromptText()` 对每个格位始终输出 `!cell.manualOverride.isEmpty() ? cell.manualOverride : cell.originalToken`。

---

## 6. 会话与 IPC 状态模型

### 6.1 `SessionController` 新增只读属性

- `Q_PROPERTY(QString candidateHintText READ candidateHintText NOTIFY currentCandidatesChanged)`
  - 返回 `"词表暂无匹配项，可继续输入或按空格拆分"` 的充分必要条件：`!m_candidatesDismissedByEsc`、当前锚定格位存在且 `cell.isZeroHitAlphabetic == true`；其他所有情况均返回空字符串 `""`。

### 6.2 `babel::ipc::KeyDownResponsePayload`（C++）与 `KeyDownResult`（Swift）

| 字段 | 变更类型 | 类型 | 说明 |
|------|----------|------|------|
| `candidates` | **语义更新** | `std::vector<std::string>` / `[String]` | 承载面向展示的 `displayText`（如 `"hei 黑"`） |
| `candidateHint` | **新增** | `std::string` / `String` | 非空时表示只读零命中中性提醒文案，前端不可编号、不可点击或数字选中 |

### 6.3 交互状态转换表

| 当前状态 | 用户动作 | 下一状态 | 副作用与前端表现 |
|----------|----------|----------|------------------|
| `Idle` | 键入英文字母（IMKit）或输入任意字符（工作台） | `Composing` | 执行分词、构建 `PinyinLattice`；原始词元保持原文 |
| `Composing`（字母词元命中 `>= 1`） | 键入下一个字母 / 移动光标 | `Composing` | 重置 `m_candidatePageIndex = 0`、`m_candidatesDismissedByEsc = false`，实时更新候选列表（`candidateHintText = ""`） |
| `Composing`（字母词元无命中） | 键入字母致超纲 / 误连打 `wojintian` | `ZeroHitHint` | `currentCandidates = []`，`candidateHintText = "词表暂无匹配项，可继续输入或按空格拆分"` |
| `ZeroHitHint` | 退格（如 `wojintian` -> `wo`）或按空格拆分 | `Composing` / 下一个词元 | 若重新命中词库，`candidateHintText` 清空并立即恢复候选；按空格后开启新词元并清除上一词零命中提示 |
| `ZeroHitHint` | 按数字键 `1–9` | 保持或将数字作为字符录入（IMKit） | 零上屏替换；绝不将提示文案写入文本 |
| `Composing`（候选非空） | 按 `1–9` 选择当前页候选 `N` | `SelectedDismissed` | 将 `surfaceForm` 写入 `manualOverride`，更新调试预览/快流与慢流；置 `m_candidatesDismissedByEsc = true` 立即收起候选栏 |
| `Composing` 或 `ZeroHitHint` | 按第 1 次 `Esc` | `DismissedByEsc` | `dismissCandidates()` 返回 `true`，隐藏候选栏与中性提示，保留已输入文本与已有 `manualOverride` |
| `DismissedByEsc` / `SelectedDismissed` | 按第 2 次 `Esc` | `Idle` | `dismissCandidates()` 返回 `false`，清空整句输入与会话状态 |
