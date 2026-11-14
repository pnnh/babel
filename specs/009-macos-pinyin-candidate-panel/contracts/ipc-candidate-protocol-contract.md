# Contract: Unix Domain Socket 候选分页与步进选词 IPC 契约

**适用范围**: Swift `BabelInputMethod` 与 C++ `UnixDomainSocketServer` 之间的 Phase 2 按键与候选窗交互协议（扩展 `specs/008-macos-imk-stub-ipc/contracts/ipc-protocol-contract.md`）。

---

## 1. `KEY_DOWN` 报文交互扩展

### 1.1 请求载荷（保持不变）
```json
{
  "seq": 12,
  "type": "KEY_DOWN",
  "payload": {
    "keyCode": 15,
    "modifiers": 0,
    "characters": "r"
  }
}
```

### 1.2 响应载荷（扩展字段）
```json
{
  "seq": 12,
  "type": "KEY_DOWN",
  "payload": {
    "consumed": true,
    "action": "UPDATE_PREEDIT",
    "markedText": "wo jin tian",
    "commitText": "",
    "candidates": ["我今天", "我", "握", "卧", "窝", "喔", "沃", "蜗", "涡"],
    "pageIndex": 0,
    "totalPages": 2
  }
}
```

### 1.3 状态流转与按键约束
1. **非组合态（空闲）**：
   * 仅小写英文字母 `'a'`~`'z'`（且无 `Command`/`Control`/`Option` 修饰键）进入组合态；
   * 其余按键返回 `consumed = false, action = "NONE", candidates = [], pageIndex = 0, totalPages = 0`。
2. **组合态**：
   * **修饰键触发**：若请求 `modifiers` 包含 Command (`1 << 20`) / Control (`1 << 18`) / Option (`1 << 19`)，服务端清空会话并透传（`consumed = false`）；
   * **字母 / 分隔符 `'`**：大小写统一转小写（保留 `'`）追加到待输入拼音，重置页码为 `0` 并重新计算候选；
   * **空格（keyCode 49）**：选择当前页第 1 项；若消耗完所有拼音，返回 `COMMIT_TEXT`；否则继续返回 `UPDATE_PREEDIT`；
   * **数字 `'1'`~`'9'`**：选择当前页第 `idx` 项；越界时保持当前 `UPDATE_PREEDIT` 且 `consumed = true`；
   * **`-`（上一页）/ `=`（下一页）**：在 `[0, totalPages - 1]` 范围内切换页码并返回更新后的 `candidates` 与 `pageIndex`；
   * **`Backspace`（keyCode 51）**：优先将最后一条 `SelectedSegment.consumedPinyin` 恢复到待输入拼音头部；否则弹出待输入拼音末尾字母。若彻底为空则退出组合态并返回 `markedText = "", candidates = []`；
   * **`Enter`（keyCode 36 / 76）**：确认上屏当前未选拼音与前序内容（原文上屏能力），退出组合态；
   * **`Escape`（keyCode 53）**：清空当前组合并退出组合态，返回 `consumed = true, action = "UPDATE_PREEDIT", markedText = "", candidates = []`。

---

## 2. `RESET` 单向重置契约

* 前端在 `deactivateServer` 或用户按下修饰快捷键之前（或伴随触发时）可向后端单向发送：
  ```json
  {
    "seq": 13,
    "type": "RESET",
    "payload": {}
  }
  ```
* 服务端收到后立即清空 `m_currentComposingText`、`m_selectedSegments`、`m_allCandidates` 与 `m_currentPage`，无需回发响应包，前端同步隐藏 `CandidatePanel`。

