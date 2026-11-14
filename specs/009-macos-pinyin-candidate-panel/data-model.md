# Data Model: macOS 原生基础拼音候选与光标跟随 Panel

**Feature**: `009-macos-pinyin-candidate-panel` | **Date**: 2026-11-14

---

## 1. IPC 报文数据结构扩展（C++ & Swift）

### 1.1 `KeyDownResponsePayload`

在 `specs/008-macos-imk-stub-ipc` 定义的基础上向后兼容扩展候选词分页字段：

```json
{
  "consumed": true,
  "action": "UPDATE_PREEDIT",
  "markedText": "wo jin tian",
  "commitText": "",
  "candidates": ["我今天", "我", "握", "卧", "窝", "喔", "沃", "蜗", "涡"],
  "pageIndex": 0,
  "totalPages": 3
}
```

| 字段名 | 类型 | 默认值 | 说明 |
| :--- | :--- | :--- | :--- |
| `consumed` | `bool` | `false` | 前端是否消费当前按键 |
| `action` | `string` | `"NONE"` | `"NONE"` / `"UPDATE_PREEDIT"` / `"COMMIT_TEXT"` |
| `markedText` | `string` | `""` | 显示于宿主光标处的带下划线预编辑文本（含音节空格与步进已选汉字） |
| `commitText` | `string` | `""` | 当 `action == "COMMIT_TEXT"` 时原子化插入光标的最终文本 |
| `candidates` | `string[]` | `[]` | 当前页候选词列表（最多 9 项，对应数字键 `1~9`） |
| `pageIndex` | `int` | `0` | 当前页码（0 起始） |
| `totalPages` | `int` | `0` | 总页数（当 `candidates` 为空时为 `0`） |

---

## 2. 后端候选检索实体（`babel::fastpath`）

### 2.1 `ImeCandidate`
```cpp
struct ImeCandidate {
  std::string surfaceForm;        // 候选中文词形或英文兜底串
  std::size_t matchedLength = 0;  // 该候选消费的 rawPinyin 字节长度（含 '\''）
  double weight = 0.0;            // 排序权重
};
```

### 2.2 `ImeSegmentationResult`
```cpp
struct ImeSegmentationResult {
  std::string formattedPreedit;         // 如 "wo jin tian"
  std::vector<std::string> syllables;   // 如 ["wo", "jin", "tian"]
  std::vector<ImeCandidate> candidates; // 排序去重后的完整候选池
};
```

---

## 3. 守护进程组合会话状态（`UnixDomainSocketServer`）

```cpp
struct SelectedSegment {
  std::string surfaceForm;     // 已选定的中文词片段（如 "我"）
  std::string consumedPinyin;  // 该片段消费的原始拼音串（用于 Backspace 可逆回退）
};
```

状态成员：
* `m_currentComposingText` (`std::string`): 尚未选定的原始拼音串（小写字母与 `'`）。
* `m_selectedSegments` (`std::vector<SelectedSegment>`): 步进选词已确认的前缀片段列表。
* `m_allCandidates` (`std::vector<ImeCandidate>`): 当前 `m_currentComposingText` 对应的全量排序候选池。
* `m_formattedRemainingPreedit` (`std::string`): 剩余未选拼音切分音节空格拼接文本。
* `m_currentPage` (`int`): 当前所在候选页索引（每页固定 `kCandidatePageSize = 9`）。

---

## 4. 前端 Swift 视图状态（`CandidatePanel`）

* `CandidatePanel`（`@MainActor`，单例 `CandidatePanel.shared`）
* 展示输入：`candidates: [String]`、`pageIndex: Int`、`totalPages: Int`、`cursorRect: NSRect`。
* 呈现组件：圆角毛玻璃 `NSVisualEffectView`（`.popover`），内含横向候选词 `NSStackView`，第 1 项以系统强调色圆角背景高亮，页码大于 1 时在右侧附带 `"<pageIndex+1>/<totalPages>  - ="` 翻页提示。

