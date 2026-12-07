# Data Model: 系统输入法句中光标编辑、跨平台按键映射与 Stale 慢流同步修复

**Feature**: `022-ime-cursor-editing-and-stale-sync` | **Date**: 2026-12-07

## 1. 跨平台按键抽象 (`babel/src/session/ImeKeyEvent.h`)

```cpp
enum class ImeKey {
  Unknown,
  Left,
  Right,
  Home,
  End,
  Backspace,
  ForwardDelete,
  Enter,
  Escape,
  Space,
  Tab,
  Minus,
  Equal,
  Printable,
};

enum class ImeModifier : unsigned int {
  None = 0,
  Shift = 1u << 0,
  Alt = 1u << 1,      // macOS Option / Windows Alt / Linux Alt
  Control = 1u << 2,
  Meta = 1u << 3,     // macOS Command / Windows Win / Linux Super
};

struct ImeKeyEvent {
  ImeKey key = ImeKey::Unknown;
  std::string characters;
  unsigned int modifiers = 0;  // ImeModifier 位掩码组合
};
```

- 提供三个纯映射函数：
  - `translateMacOsKeyEvent(int keyCode, const std::string &characters, int nativeModifiers)`
  - `translateWindowsKeyEvent(unsigned int virtualKey, const std::string &characters, unsigned int nativeModifiers)`
  - `translateLinuxKeyEvent(unsigned int keysym, const std::string &characters, unsigned int nativeModifiers)`

## 2. 会话状态扩展 (`SessionController`)

| 字段 / 方法 | 类型 | 说明 |
|---|---|---|
| `m_imeCursorPosition` | `int`（默认 `0`） | 系统输入法预编辑文本内的 UTF-16 光标偏移；始终钳位在 `[0, QString::fromStdString(m_imeComposingText).size()]` |
| `resetImeSession()` | 成员函数 | 清空 `m_imeComposingText` 时同步将 `m_imeCursorPosition` 归零 |
| `syncImeComposingPipeline()` | 成员函数 | 调用 `submitKeystrokes(qBuffer, m_imeCursorPosition)` 替代原末尾长度传参 |
| `handleImeKeyEvent(const ImeKeyEvent &)` | 公共方法 | 跨平台逻辑按键主处理入口；`handleImeKeyDown(...)` 通过 `translateMacOsKeyEvent(...)` 委托调用 |

## 3. IPC 协议扩展

### 3.1 `babel::ipc::KeyDownResponsePayload`（[IpcMessage.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/ipc/IpcMessage.h#L29-L41)）

| 字段 | 类型 | 默认值 | 说明 |
|---|---|---|---|
| `cursorPosition` | `int` | `-1` | 预编辑文本内的 UTF-16 光标偏移；`-1`（缺省）表示回退至 `markedText` 末尾 |

- JSON 序列化（`IpcMessage::makeKeyDownResponse`）：写入 `"cursorPosition": payload.cursorPosition`。
- Swift 接收端（`IpcClient.swift` `KeyDownResult`）：新增 `public let cursorPosition: Int`（缺省解析为 `-1`）。

## 4. 按词元跳转算法（`Alt+Left` / `Alt+Right`）

基于 `QString qText = QString::fromStdString(m_imeComposingText)`（UTF-16 偏移 `pos`）：
- **`Alt+Left`**：
  1. 若 `pos <= 0`，停在 `0`；
  2. 先左移跳过紧邻 `pos` 左侧的连续分隔符（`ch.isSpace() || FastCorrector::isWordBoundaryDelimiter(ch)`）；
  3. 再继续左移跳过该词元的所有非分隔字符，停在该词元起始处（`0` 或分隔符右侧）。
- **`Alt+Right`**：
  1. 若 `pos >= len`，停在 `len`；
  2. 若当前位于非分隔字符中，先右移跳过当前词元剩余非分隔字符；
  3. 再跳过紧随其后的连续分隔符，停在下一词元起始处（若后无词元则停在 `len`）。

*(说明：此策略与 macOS/VSCode/编辑器的词首跳转习惯一致，如 `"meiyou chifan"` 光标在 `c` 时 `Alt+Right` 跨过 `"chifan"` 到末尾，`Alt+Left` 从末尾跳到 `"chifan"` 的 `c`，再按一次跳到 `"meiyou"` 的 `m`。)*
