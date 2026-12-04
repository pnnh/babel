# 统一检索、QML 与 IPC 接口契约：`013-unified-prefix-candidate-ux`

**Branch**: `013-unified-prefix-candidate-ux` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/013-unified-prefix-candidate-ux/spec.md)

本契约明确规范 `013-unified-prefix-candidate-ux` 中快流引擎（`babel::fastpath`）、会话控制器（`SessionController` ↔ `Main.qml`）及 macOS IMKit 守护进程通信（`UnixDomainSocketServer` ↔ `IpcClient` / `CandidatePanel`）之间的对外可观察接口。

---

## 一、快流统一检索与方案 B 排序契约（`FastCorrector` / `PinyinLattice`）

### 1.1 分词规则

1. `FastCorrector::isWordBoundaryDelimiter(QChar ch)` MUST 将空白字符、常规半/全角标点（含 `, . ! ? ; : ( ) [ ] { } " ' / \ ， 。 ！ ？ ； ： 、 （ ） 【 】 《 》 “ ” ‘ ’`）以及 **反引号 `` ` ``** 均识别为词边界分隔符；继续排除 `-`、`_`、`＿`。
2. 反引号 `` ` `` 不再触发任何特殊前置语法状态，`` "`wo" `` MUST 被切分为标点词元 ``"`"`` 与纯字母词元 `"wo"` 两个独立格位。
3. 不允许任何音节分隔符（如 `'`）或未收录多音节字符串自动切分合成行为（如 `"wojintian"` MUST 作为单个完整词元检索，不再调用多音节拼接或音节 DP 切分）。

### 1.2 统一匹配触发与渐进范围

针对纯 ASCII 字母词元 `token`（设小写形式为 `lowerToken`，长度为 `L`）：

- **若 `L == 1`**：
  - MUST 仅执行精确匹配（即 `ExactEnglish`、`ExactPinyinChar`、`ExactPinyinWord`）；
  - MUST NOT 执行任何长度超过 1 的前缀检索。
- **若 `L >= 2`**：
  - 执行精确匹配 + 渐进前缀匹配；
  - 无论英文词表还是拼音词典，前缀命中键长 MUST 满足：`key.size() <= L + maxPrefixOverreach`（默认 `maxPrefixOverreach = 6`），且 `key != lowerToken`（严格真前缀归入前缀层，相等者归入精确层）。
- 精确层与前缀层均允许在非光标锚定格位保持精确检索，或者按 `enablePrefixPrediction` 控制前缀仅在当前锚定编辑词元展开（`buildLattice` 保持对当前活跃词元开启 `enablePrefixPrediction = true`，避免无关历史词元做无谓前缀遍历）。

### 1.3 方案 B 分层排序与首页跨类配额

检索命中的有效条目按以下六层分组，各层内部按词频权重降序排列并跨组对同一纯文本去重（英文按小写去重，拼音按 `<matchedPinyin> <surfaceForm>` 组合或 `surfaceForm` 去重规则保证无重复条目）：

1. **第 1 层**：`ExactEnglish`（命中英文常用词表精确词形）
2. **第 2 层**：`ExactPinyinChar`（精确全拼单字，UTF-8 码点数 `== 1`）
3. **第 3 层**：`ExactPinyinWord`（精确全拼词组，UTF-8 码点数 `>= 2`）
4. **第 4 层**：`PrefixEnglish`（`L >= 2`，`word.size() <= L + 6` 的英文前缀）
5. **第 5 层**：`PrefixPinyinChar`（`L >= 2`，`pinyinFull.size() <= L + 6` 的单字前缀）
6. **第 6 层**：`PrefixPinyinWord`（`L >= 2`，`pinyinFull.size() <= L + 6` 的词组前缀）

**第 1 页（索引 `0`–`8`，共 9 个槽位）配额与让渡规则**：

1. 第 1–3 层（精确命中）按顺序全量优先放入，占据前 `E` 个位置（若 `E >= 9`，首页即由精确项顺序填满，后续精确与前缀顺延至第 2 页起）。
2. 若 `E < 9`，设第 1 页剩余槽位 `R = 9 - E`：
   - **第一轮基础配额**：按 `PrefixEnglish` → `PrefixPinyinChar` → `PrefixPinyinWord` 顺序，每类至多取用 `min(3, R_remaining)` 条填充首页；
   - **第二轮空槽顺延**：若上述三类中部分类别实际可用条目不足 3 条导致第一轮后仍未填满 9 个槽位，则按同一顺序（`PrefixEnglish` → `PrefixPinyinChar` → `PrefixPinyinWord`）依次从各前缀类别的剩余条目中补位，直至填满 9 项或全部命中耗尽。
3. **第 2 页起（索引 `>= 9` 至上限 `90`）**：按 `PrefixEnglish` 剩余全量 → `PrefixPinyinChar` 剩余全量 → `PrefixPinyinWord` 剩余全量依次接续输出。

### 1.4 候选展示与上屏文本格式

- `CandidateEntry::displayText`：
  - `ExactEnglish` / `PrefixEnglish` / `Passthrough`：`surfaceForm`（如 `"he"`、`"hello"`）
  - `ExactPinyinChar` / `ExactPinyinWord` / `PrefixPinyinChar` / `PrefixPinyinWord`：`QString("%1 %2").arg(matchedPinyin, surfaceForm)`（如 `"he 和"`、`"hei 黑"`、`"heqi 和气"`）
- `CandidateEntry::surfaceForm`：纯净目标写入文本（`"he"`、`"hello"`、`"和"`、`"黑"`、`"和气"`），不包含展示用的拼音前缀。

### 1.5 策略 A 渲染契约

- `PinyinLattice::toDisplayText()`：遍历 `cells`，每个格位输出 `!cell.manualOverride.isEmpty() ? cell.manualOverride : cell.originalToken`；保留相邻纯 ASCII 英文格位间插入单空格的拼接规则。
- `PinyinLattice::toAnnotatedPromptText()`：采用完全相同的策略 A 纯文本输出逻辑，不再注入任何多候选 `⟦...⟧` 或括号原词标注。

---

## 二、QML ↔ C++（`SessionController`）接口契约增量

| 成员 | 类型 | 签名 / 语义 |
|------|------|-------------|
| `candidateHintText` | **新增只读 `Q_PROPERTY`** | `QString candidateHintText() const`（绑定信号：`NOTIFY currentCandidatesChanged`） |
| `currentCandidates` | **既有只读 `Q_PROPERTY`** | 返回 `QVariantList`，每项 `{"number": int(1..9), "text": QString}`；`text` 改为取自 `CandidateEntry::displayText` |
| `selectCandidate(int number)` | **修改行为** | 将 `CandidateEntry::surfaceForm` 写入 `m_manualOverrides[tokenIdx]`；随后置 `m_candidatesDismissedByEsc = true` 并刷新快慢流预览与发出变更信号 |
| `dismissCandidates()` | **扩展语义** | 当 `activeCandidateCell() != nullptr` 或 `candidateHintText()` 非空时均置 `m_candidatesDismissedByEsc = true`、发出 `currentCandidatesChanged()` 与 `imeCompositionChanged()` 并返回 `true`；否则返回 `false` |

### `Main.qml` 交互绑定约定

1. 输入框 placeholder 及候选栏空态默认指引文案 MUST 移除所有 `` "` 引导拼音" `` 字样，改为说明统一空格分词与混合渐进候选规则。
2. 候选栏展示优先级：
   - 若 `SessionController.currentCandidates.length > 0`：展示带编号 `1–9` 的候选胶囊流与左右翻页箭头。
   - 若 `SessionController.currentCandidates.length === 0 && SessionController.candidateHintText.length > 0`：展示中性只读提醒文案 `SessionController.candidateHintText`（无数字编号、无点击选词能力）。
   - 其余情况：展示默认静默操作提示。
3. 移除 `onCursorPositionChanged` 中失效的 `&& !floatingWindow.visible` 判断条件，确保主窗口光标移动时正常触发 `submitKeystrokes(text, cursorPosition)`。

---

## 三、IPC（`UnixDomainSocketServer` ↔ macOS IMKit）协议契约增量

### 3.1 `KEY_DOWN` 与 `POLL_PREVIEW` 响应 JSON

在既有 JSON `payload` 中**保留全部已有字段**并新增可选字段 `candidateHint`：

```json
{
  "consumed": true,
  "action": "UPDATE_PREEDIT",
  "markedText": "wo he",
  "commitText": "",
  "candidates": ["he", "he 和", "he 河", "hello", "hei 黑", "heqi 和气"],
  "candidateHint": "",
  "pageIndex": 0,
  "totalPages": 3,
  "previewText": "wo he",
  "previewState": "Debouncing",
  "learningTip": ""
}
```

- **字段约束**：
  - `candidates`：每项为面向展示的 `displayText`；零命中状态下为空数组 `[]`。
  - `candidateHint`：仅当当前活跃字母词元在三类词库均无命中且未被 `Esc` 收起时为 `"词表暂无匹配项，可继续输入或按空格拆分"`；其他情况恒为 `""`。
  - 向后兼容：若旧版消费端未读取 `candidateHint`，其余字段格式完全兼容。

### 3.2 `handleImeKeyDown()` 输入入口与键位行为

1. **空组字态入口**：移除 `characters[0] == '`'` 分支，仅当首字符为 ASCII 字母（`a-z` / `A-Z`）时进入组字状态。
2. **两段式 `Esc`（`keyCode == 53`）**：当候选栏非空或 `candidateHintText` 非空时，首次 `Esc` 调用 `dismissCandidates()` 收起提示/候选栏并保留 `markedText`；再次 `Esc` 清空会话并还原为无预编辑态。
3. **数字键 `1–9` 与翻页键 `-`/`=`**：仅当 `activeCandidateCell() != nullptr` 时拦截用于选词与翻页；处于零命中中性提示状态（`candidates.empty()`）时，不触发任何候选上屏或翻页动作（作为普通可打印字符进入组合串或保持原状）。

### 3.3 Swift 客户端（`IpcClient.swift` / `BabelInputController.swift` / `CandidatePanel.swift`）

1. `KeyDownResult` 新增 `public let candidateHint: String`（缺省回退 `""`）。
2. `BabelInputController`：展示条件从 `result.previewText.isEmpty && result.candidates.isEmpty` 更新为 `result.previewText.isEmpty && result.candidates.isEmpty && result.candidateHint.isEmpty`，保证在仅剩提示或预览时面板可正常显示并传递 `candidateHint`。
3. `CandidatePanel.update(...)`：新增 `candidateHint: String` 参数；当 `candidates.isEmpty && !candidateHint.isEmpty` 时，在候选区域展示单条中性提示标签（不渲染数字序号或高亮选中框），并更新 `separatorBox` 的可见条件为 `hasPreview && (hasCandidates || hasHint)`。
